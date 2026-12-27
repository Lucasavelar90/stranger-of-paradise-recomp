#include <android/hardware_buffer.h>
#include <errno.h>
#include <time.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define BB_PRESENT_MAGIC 0x52504242u
#define BB_PRESENT_VERSION 3u
#define BB_PRESENT_MAX_BUFFERS 8u
enum {
    BB_PRESENT_HELLO = 1,
    BB_PRESENT_BUFFER = 2,
    BB_PRESENT_FRAME = 3,
    BB_PRESENT_RELEASE = 4,
    BB_PRESENT_RESET = 5,
    BB_PRESENT_BYE = 6,
    BB_PRESENT_MODE = 7,
};
typedef struct {
    uint32_t magic;
    uint16_t version, type;
    uint32_t generation;
    union { uint32_t index, flags; };
    uint32_t width, height, format, count;
    uint64_t frame;
} bb_present_msg;

static int send_msg(int sock, const bb_present_msg *m) {
    struct iovec iov = {(void *)m, sizeof *m};
    struct msghdr mh = {0};
    mh.msg_iov = &iov; mh.msg_iovlen = 1;
    return sendmsg(sock, &mh, MSG_NOSIGNAL) == (ssize_t)sizeof *m ? 0 : -1;
}
static int recv_msg(int sock, bb_present_msg *m, int *fd) {
    struct iovec iov = {m, sizeof *m};
    char ctrl[CMSG_SPACE(sizeof(int) * 4)] = {0};
    struct msghdr mh = {0};
    mh.msg_iov = &iov; mh.msg_iovlen = 1;
    mh.msg_control = ctrl; mh.msg_controllen = sizeof ctrl;
    *fd = -1;
    ssize_t n;
    do { n = recvmsg(sock, &mh, MSG_CMSG_CLOEXEC); } while (n < 0 && errno == EINTR);
    for (struct cmsghdr *c = (n >= 0 && mh.msg_controllen) ? CMSG_FIRSTHDR(&mh) : 0; c; c = CMSG_NXTHDR(&mh, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            size_t cnt = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            for (size_t i = 0; i < cnt; ++i) {
                int g; memcpy(&g, CMSG_DATA(c) + i * sizeof(int), sizeof g);
                if (*fd < 0) *fd = g; else close(g);
            }
        }
    }
    return (n == (ssize_t)sizeof *m && m->magic == BB_PRESENT_MAGIC) ? 0 : -1;
}
static void dump_ahb(AHardwareBuffer *buf, uint64_t frame, const char *dir) {
    AHardwareBuffer_Desc d;
    AHardwareBuffer_describe(buf, &d);
    void *ptr = NULL;
    if (AHardwareBuffer_lock(buf, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, NULL, &ptr) != 0 || !ptr) {
        fprintf(stderr, "present-cap: lock failed on frame %llu\n", (unsigned long long)frame);
        return;
    }
    char path[512];
    snprintf(path, sizeof path, "%s/shot_%llu.ppm", dir, (unsigned long long)frame);
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%u %u\n255\n", d.width, d.height);
        uint8_t *rowbuf = malloc((size_t)d.width * 3);
        if (rowbuf) {
            uint64_t sum = 0;
            for (uint32_t y = 0; y < d.height; ++y) {
                const uint8_t *src = (const uint8_t *)ptr + (size_t)y * d.stride * 4;
                for (uint32_t x = 0; x < d.width; ++x) {
                    uint8_t r = src[x*4+0], g = src[x*4+1], b = src[x*4+2];
                    rowbuf[x*3+0] = r; rowbuf[x*3+1] = g; rowbuf[x*3+2] = b;
                    sum += r + g + b;
                }
                fwrite(rowbuf, 1, (size_t)d.width * 3, f);
            }
            free(rowbuf);
            fprintf(stderr, "present-cap: saved %s (%ux%u fmt=%u rgb_sum=%llu)\n",
                    path, d.width, d.height, d.format, (unsigned long long)sum);
        }
        fclose(f);
    }
    AHardwareBuffer_unlock(buf, NULL);
}

#include "hud.inc"
int main(int argc, char **argv) { uint64_t start=0;
    if (argc < 3) return 2;
    const char *out_dir = argv[1];
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv) != 0) { perror("socketpair"); return 1; }
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return 1; }
    if (pid == 0) {
        close(sv[0]);
        char fdstr[16];
        snprintf(fdstr, sizeof fdstr, "%d", sv[1]);
        setenv("BB_PRESENT_FD", fdstr, 1);
        setenv("BB_PRESENT_SOCKET", "/tmp/cap.sock", 1);
        execvp(argv[2], &argv[2]);
        perror("execvp");
        _exit(127);
    }
    close(sv[1]);
    int cli = sv[0];
    AHardwareBuffer *bufs[BB_PRESENT_MAX_BUFFERS] = {0};
    uint32_t cur_gen = 0;
    for (;;) {
        bb_present_msg m; int fd = -1;
        if (recv_msg(cli, &m, &fd) != 0) { if (fd >= 0) close(fd); break; }
        if (m.type == BB_PRESENT_HELLO) {
            cur_gen = m.generation;
            bb_present_msg ans = {BB_PRESENT_MAGIC, BB_PRESENT_VERSION, BB_PRESENT_HELLO, m.generation, {0}, m.width, m.height, m.format, m.count, 0};
            send_msg(cli, &ans);
        } else if (m.type == BB_PRESENT_RESET) {
            for (uint32_t i = 0; i < BB_PRESENT_MAX_BUFFERS; ++i) {
                if (bufs[i]) { AHardwareBuffer_release(bufs[i]); bufs[i] = NULL; }
            }
            cur_gen = m.generation;
        } else if (m.type == BB_PRESENT_BUFFER) {
            AHardwareBuffer *b = NULL;
            if (AHardwareBuffer_recvHandleFromUnixSocket(cli, &b) == 0 && b && m.index < BB_PRESENT_MAX_BUFFERS) {
                if (bufs[m.index]) AHardwareBuffer_release(bufs[m.index]);
                bufs[m.index] = b;
            }
        } else if (m.type == BB_PRESENT_FRAME) {
            if (fd >= 0) {
                struct pollfd p = {fd, POLLIN, 0};
                poll(&p, 1, 1000);
                close(fd); fd = -1;
            }
            if(!start && m.frame>=900 && m.frame%3==0 && m.index<8 && bufs[m.index] && hud(bufs[m.index])){start=m.frame;fprintf(stderr,"ARENA %llu\n",(unsigned long long)start);FILE* g=fopen("arena","w");if(g)fclose(g);} if(start && m.frame>=start+161){fprintf(stderr,"DONE 160\n");kill(pid,SIGKILL);break;} if(m.frame>=800){struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); fprintf(stderr,"PACE %llu %lld\n",(unsigned long long)m.frame,(long long)t.tv_sec*1000000000+t.tv_nsec);} if (m.generation == cur_gen && m.index < BB_PRESENT_MAX_BUFFERS && bufs[m.index] &&
                (start && (m.frame==start+18 || m.frame==start+80 || m.frame==start+155))) {
                dump_ahb(bufs[m.index], m.frame, out_dir);
            }
            bb_present_msg rel = {BB_PRESENT_MAGIC, BB_PRESENT_VERSION, BB_PRESENT_RELEASE, m.generation, {m.index}, 0, 0, 0, 0, m.frame};
            send_msg(cli, &rel);
        } else if (m.type == BB_PRESENT_BYE) {
            if (fd >= 0) close(fd);
            break;
        }
        if (fd >= 0) close(fd);
    }
    for (uint32_t i = 0; i < BB_PRESENT_MAX_BUFFERS; ++i) if (bufs[i]) AHardwareBuffer_release(bufs[i]);
    close(cli);
    int st = 0; waitpid(pid, &st, 0);
    return 0;
}
