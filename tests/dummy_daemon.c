#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t g_running = 1;

static void on_term(int sig)
{
    (void)sig;
    g_running = 0;
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_term;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);

    printf("[dummy_daemon] Running (PID=%d)\n", (int)getpid());
    fflush(stdout);

    while (g_running) {
        pause();
    }

    printf("[dummy_daemon] SIGTERM caught -> exiting cleanly\n");
    fflush(stdout);
    return 0;
}
