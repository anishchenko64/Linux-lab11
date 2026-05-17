#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <execinfo.h>
#include <sys/ucontext.h>
#include <ucontext.h>
#include <stdint.h>
#include <fcntl.h>

#define LOG_FILE "crash.log"
#define MAX_FRAMES 20

static char *g_argv0 = NULL;

/* Запис рядка у файловий дескриптор (async-signal-safe) */
static void fd_wr(int fd, const char *s) {
    while (*s) {
        ssize_t r = write(fd, s, strlen(s));
        if (r <= 0) return;
        s += r;
    }
}

static void fd_wr_dec(int fd, long v) {
    char buf[32];
    int i = 0;
    unsigned long x;
    if (v < 0) { fd_wr(fd, "-"); x = (unsigned long)(-(v + 1)) + 1UL; }
    else x = (unsigned long)v;
    do { buf[i++] = (char)('0' + (x % 10)); x /= 10; }
    while (x != 0 && i < (int)sizeof(buf));
    while (i > 0) {
        char c = buf[--i];
        write(fd, &c, 1);
    }
}

static void fd_wr_hex(int fd, uint64_t v) {
    static const char hex[] = "0123456789abcdef";
    char buf[18];
    buf[0] = '0'; buf[1] = 'x';
    int started = 0, pos = 2;
    for (int shift = 60; shift >= 0; shift -= 4) {
        unsigned int nib = (unsigned int)((v >> shift) & 0xfU);
        if (nib != 0 || started || shift == 0) {
            buf[pos++] = hex[nib];
            started = 1;
        }
    }
    buf[pos++] = '\0';
    fd_wr(fd, buf);
}

static void sigsegv_handler(int sig, siginfo_t *si, void *ctx) {
    /* Відкриваємо лог-файл */
    int fd = open(LOG_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) fd = STDERR_FILENO;

    fd_wr(fd, "\n========== CRASH REPORT ==========\n");

    /* Час */
    fd_wr(fd, "time:          ");
    char timebuf[32];
    time_t t = time(NULL);
    struct tm *tm_info = localtime(&t);
    strftime(timebuf, sizeof(timebuf), "%Y-%m-%d %H:%M:%S", tm_info);
    fd_wr(fd, timebuf);
    fd_wr(fd, "\n");

    /* PID */
    fd_wr(fd, "PID:           ");
    fd_wr_dec(fd, (long)getpid());
    fd_wr(fd, "\n");

    /* Сигнал */
    fd_wr(fd, "signal:        SIGSEGV (");
    fd_wr_dec(fd, (long)sig);
    fd_wr(fd, ")\n");

    /* Fault address */
    if (si != NULL) {
        fd_wr(fd, "fault address: ");
        fd_wr_hex(fd, (uint64_t)(uintptr_t)si->si_addr);
        fd_wr(fd, "\n");
        fd_wr(fd, "si_code:       ");
        fd_wr_dec(fd, (long)si->si_code);
        fd_wr(fd, "\n");
    }

    /* Регістри (x86-64) */
#if defined(__x86_64__)
    if (ctx != NULL) {
        ucontext_t *uc = (ucontext_t *)ctx;
        greg_t *g = uc->uc_mcontext.gregs;
        fd_wr(fd, "--- registers ---\n");
        fd_wr(fd, "RIP: "); fd_wr_hex(fd, (uint64_t)g[REG_RIP]); fd_wr(fd, "\n");
        fd_wr(fd, "RSP: "); fd_wr_hex(fd, (uint64_t)g[REG_RSP]); fd_wr(fd, "\n");
        fd_wr(fd, "RBP: "); fd_wr_hex(fd, (uint64_t)g[REG_RBP]); fd_wr(fd, "\n");
        fd_wr(fd, "RAX: "); fd_wr_hex(fd, (uint64_t)g[REG_RAX]); fd_wr(fd, "\n");
        fd_wr(fd, "RDI: "); fd_wr_hex(fd, (uint64_t)g[REG_RDI]); fd_wr(fd, "\n");
    }
#endif

    /* Stack trace через backtrace (не async-signal-safe, але для демо прийнятно) */
    fd_wr(fd, "--- stack trace ---\n");
    void *frames[MAX_FRAMES];
    int n = backtrace(frames, MAX_FRAMES);
    backtrace_symbols_fd(frames, n, fd);

    fd_wr(fd, "===================================\n");

    if (fd != STDERR_FILENO) close(fd);

    /* Виводимо повідомлення у stderr */
    fd_wr(STDERR_FILENO, "[crash] SIGSEGV caught. Log saved to " LOG_FILE "\n");
    fd_wr(STDERR_FILENO, "[crash] Restarting...\n");

    /* Перезапуск через execv */
    if (g_argv0 != NULL) {
        char *args[] = { g_argv0, NULL };
        execv(g_argv0, args);
    }

    /* Якщо execv не вдався — завершуємо */
    _exit(1);
}

static void install_handler(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = sigsegv_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
}

/* Лічильник запусків (через файл) */
static int get_run_count(void) {
    FILE *f = fopen(".run_count", "r");
    if (!f) return 0;
    int n = 0;
    fscanf(f, "%d", &n);
    fclose(f);
    return n;
}

static void set_run_count(int n) {
    FILE *f = fopen(".run_count", "w");
    if (!f) return;
    fprintf(f, "%d\n", n);
    fclose(f);
}

int main(int argc, char *argv[]) {
    (void)argc;
    g_argv0 = argv[0];

    install_handler();

    int run = get_run_count();
    set_run_count(run + 1);

    printf("=== Варіант 1: SIGSEGV handler з перезапуском ===\n");
    printf("Запуск #%d  (PID=%d)\n\n", run + 1, getpid());

    if (run >= 2) {
        printf("Програму вже перезапускали %d раз(и). Завершуємо нормально.\n", run);
        printf("Лог збережено у файл: " LOG_FILE "\n");
        set_run_count(0); /* скидаємо лічильник */
        return 0;
    }

    printf("Зараз відбудеться SIGSEGV (запис за нульовим вказівником)...\n");
    fflush(stdout);

    /* Навмисна помилка */
    volatile int *p = (int *)0;
    *p = 42;

    return 0;
}
