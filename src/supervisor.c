#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static volatile sig_atomic_t g_stop_requested = 0;

static void handle_stop_signal(int sig)
{
    (void)sig;
    g_stop_requested = 1;
}

static int install_signal_handlers(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop_signal;
    sigemptyset(&sa.sa_mask);
    /* sa_flags = 0 so waitpid() wakes up immediately with EINTR on SIGTERM */
    sa.sa_flags = 0;

    if (sigaction(SIGTERM, &sa, NULL) != 0) {
        return -1;
    }
    if (sigaction(SIGINT, &sa, NULL) != 0) {
        return -1;
    }
    return 0;
}

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

int main(int argc, char *argv[])
{
    const char *daemon_path = (argc > 1) ? argv[1] : "/usr/bin/vault_daemon";

    if (install_signal_handlers() != 0) {
        perror("[supervisor] sigaction failed");
        return 1;
    }

    printf("[supervisor] Started (PID=%d), managing: %s\n",
           (int)getpid(), daemon_path);
    fflush(stdout);

    while (!g_stop_requested) {
        pid_t child_pid = fork();

        if (child_pid < 0) {
            perror("[supervisor] fork failed");
            sleep_ms(500);
            continue;
        }

        if (child_pid == 0) {
            /* Child process: replace image with the daemon binary */
            char *child_argv[2];
            child_argv[0] = (argc > 1) ? argv[1] : (char *)"/usr/bin/vault_daemon";
            child_argv[1] = NULL;

            execve(daemon_path, child_argv, environ);
            perror("[supervisor] execve failed");
            _exit(127);
        }

        /* Parent process: monitor child until it terminates */
        printf("[supervisor] Launched child PID=%d\n", (int)child_pid);
        fflush(stdout);

        int status = 0;
        int term_forwarded = 0;

        while (1) {
            if (g_stop_requested && !term_forwarded) {
                printf("[supervisor] Forwarding SIGTERM to child PID=%d\n",
                       (int)child_pid);
                fflush(stdout);
                kill(child_pid, SIGTERM);
                term_forwarded = 1;
            }

            pid_t w = waitpid(child_pid, &status, 0);
            if (w == child_pid) {
                break; /* Child reaped cleanly -> 0 zombies */
            }
            if (w < 0 && errno == EINTR) {
                continue; /* Interrupted by SIGTERM/SIGINT -> loop & forward */
            }

            perror("[supervisor] waitpid failed");
            break;
        }

        if (WIFEXITED(status)) {
            printf("[supervisor] Child PID=%d exited with code %d\n",
                   (int)child_pid, WEXITSTATUS(status));
        } else if (WIFSIGNALED(status)) {
            printf("[supervisor] Child PID=%d killed by signal %d\n",
                   (int)child_pid, WTERMSIG(status));
        }
        fflush(stdout);

        if (g_stop_requested) {
            break;
        }

        /* Unexpected crash/exit -> wait 500ms (< 2s NFR-05) then restart */
        printf("[supervisor] Restarting child in 500ms...\n");
        fflush(stdout);
        sleep_ms(500);
    }

    printf("[supervisor] Clean shutdown complete.\n");
    fflush(stdout);
    return 0;
}
