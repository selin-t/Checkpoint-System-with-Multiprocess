#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define TARGET_N 100
#define STEP_INTERVAL 10
#define CHECKPOINT_FILE "checkpoint.txt"
#define TEMP_FILE "checkpoint.tmp"
#define LOCK_FILE "checkpoint.lock"

#define BAR_WIDTH 10
#define CLEAR_LINE "\r\033[K"

typedef struct {
    int last_n;
    long long current_sum;
} Checkpoint;

typedef struct {
    int fd;
} InstanceLock;

static volatile sig_atomic_t stop_requested = 0;

static void handle_child_signal(int sig) {
    (void)sig;
    stop_requested = 1;
}

static int acquire_instance_lock(InstanceLock *lock, const char *path) {
    int fd = open(path, O_CREAT | O_RDWR, 0666);
    if (fd < 0) {
        perror("lock dosyasi acilamadi");
        return -1;
    }

    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN) {
            fprintf(stderr, "\nProgram zaten calisiyor.\n");
        } else {
            perror("\nflock basarisiz");
        }
        close(fd);
        return 0;
    }

    if (ftruncate(fd, 0) == 0) {
        char buf[64];
        int len = snprintf(buf, sizeof(buf), "%d\n", (int)getpid());
        if (len > 0) {
            ssize_t written = write(fd, buf, (size_t)len);
            (void)written;
        }
    }

    lock->fd = fd;
    return 1;
}

static void release_instance_lock(InstanceLock *lock, const char *path) {
    if (lock->fd >= 0) {
        flock(lock->fd, LOCK_UN);
        close(lock->fd);
        lock->fd = -1;
    }
    unlink(path);
}

static void print_progress(int n, long long sum, int checkpointed) {
    int percent = n * 100 / TARGET_N;
    int filled = n * BAR_WIDTH / TARGET_N;

    printf(CLEAR_LINE "[Child %d] [", getpid());
    for (int k = 0; k < BAR_WIDTH; k++) {
        putchar(k < filled ? '#' : '-');
    }
    printf("] %%%d | adım %d | toplam %lld", percent, n, sum);

    if (checkpointed) {
        printf(" | checkpoint alindi\n");
    }
    fflush(stdout);
}

static int load_checkpoint(const char *path, Checkpoint *cp) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        cp->last_n = 0;
        cp->current_sum = 0;
        return 0;
    }

    int n = 0;
    long long sum = 0;
    int matched = fscanf(fp, "%d %lld", &n, &sum);
    fclose(fp);

    if (matched != 2 || n < 0 || n > TARGET_N || sum < 0) {
        cp->last_n = 0;
        cp->current_sum = 0;
        return -1;
    }

    cp->last_n = n;
    cp->current_sum = sum;
    return 1;
}

static int save_checkpoint_atomic(const char *target_path, const char *tmp_path, const Checkpoint *cp) {
    FILE *fp = fopen(tmp_path, "w");
    if (!fp) {
        return -1;
    }

    if (fprintf(fp, "%d %lld\n", cp->last_n, cp->current_sum) < 0) {
        fclose(fp);
        unlink(tmp_path);
        return -1;
    }

    if (fflush(fp) != 0) {
        fclose(fp);
        unlink(tmp_path);
        return -1;
    }

    int fd = fileno(fp);
    if (fd >= 0) {
        fsync(fd);
    }

    if (fclose(fp) != 0) {
        unlink(tmp_path);
        return -1;
    }

    if (rename(tmp_path, target_path) != 0) {
        unlink(tmp_path);
        return -1;
    }

    return 0;
}

static void run_worker(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_child_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    Checkpoint cp;
    int status = load_checkpoint(CHECKPOINT_FILE, &cp);
    if (status < 0) {
        fprintf(stderr, "[Child %d] Bozuk checkpoint bulundu, 0'dan baslaniyor.\n", getpid());
    } else if (status == 1) {
        printf("[Child %d] Checkpoint yuklendi: last_n=%d, sum=%lld\n", getpid(), cp.last_n, cp.current_sum);
        fflush(stdout);
    } else {
        printf("[Child %d] Checkpoint yok, 1'den baslaniyor.\n", getpid());
        fflush(stdout);
    }

    if (cp.last_n >= TARGET_N) {
        _exit(0);
    }

    for (int i = cp.last_n + 1; i <= TARGET_N; i++) {
        if (stop_requested) {
            printf(CLEAR_LINE "[Child %d] Sinyal alindi, %d. adimda durduruldu.\n", getpid(), i - 1);
            fflush(stdout);
            _exit(2);
        }

        cp.current_sum += i;
        cp.last_n = i;

        usleep(150000);

        int checkpointed = 0;
        if (i % STEP_INTERVAL == 0) {
            if (save_checkpoint_atomic(CHECKPOINT_FILE, TEMP_FILE, &cp) != 0) {
                printf("\n");
                perror("[Child] Checkpoint kaydedilemedi");
                _exit(1);
            }
            checkpointed = 1;
        }

        print_progress(cp.last_n, cp.current_sum, checkpointed);
    }

    printf("[Child %d] Hesaplama tamamlandi! Toplam (1..%d) = %lld\n", getpid(), TARGET_N, cp.current_sum);
    fflush(stdout);
    _exit(0);
}

static int is_computation_finished(void) {
    Checkpoint cp;
    if (load_checkpoint(CHECKPOINT_FILE, &cp) == 1 && cp.last_n >= TARGET_N) {
        return 1;
    }
    return 0;
}

static void remove_if_exists(const char *path) {
    if (access(path, F_OK) == 0) {
        if (unlink(path) == 0) {
            printf("[Parent %d] %s silindi.\n", getpid(), path);
        } else {
            perror("unlink basarisiz");
        }
    }
}

int main(void) {
    InstanceLock lock = { .fd = -1 };
    int lock_state = acquire_instance_lock(&lock, LOCK_FILE);
    if (lock_state <= 0) {
        return EXIT_FAILURE;
    }

    remove_if_exists(CHECKPOINT_FILE);
    remove_if_exists(TEMP_FILE);

    int attempt = 0;
    int exit_code = EXIT_SUCCESS;

    while (!is_computation_finished()) {
        attempt++;
        pid_t pid = fork();

        if (pid < 0) {
            perror("fork basarisiz");
            exit_code = EXIT_FAILURE;
            break;
        }

        if (pid == 0) {
            close(lock.fd);
            run_worker();
        }

        printf("[Parent %d] Child #%d baslatildi (PID=%d)\n", getpid(), attempt, pid);
        fflush(stdout);

        int wait_status = 0;
        pid_t waited = waitpid(pid, &wait_status, 0);
        if (waited < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("waitpid hatasi");
            exit_code = EXIT_FAILURE;
            break;
        }

        if (WIFEXITED(wait_status)) {
            int code = WEXITSTATUS(wait_status);
            if (code == 0 && is_computation_finished()) {
                printf("[Parent %d] Tum adimlar basariyla tamamlandi.\n", getpid());
                break;
            }
            printf("[Parent %d] Child (PID=%d) exit kodu %d ile cikti, yeniden baslatiliyor...\n", getpid(), pid, code);
        } else if (WIFSIGNALED(wait_status)) {
            int sig = WTERMSIG(wait_status);
            printf("[Parent %d] Child (PID=%d) %d numarali sinyal ile kesildi, yeniden baslatiliyor...\n", getpid(), pid, sig);
        }

        sleep(1);
    }

    release_instance_lock(&lock, LOCK_FILE);
    return exit_code;
}
