/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "libuser.h"

static volatile unsigned long g_data_value = 1;
static volatile unsigned long g_bss_value;
static volatile int g_sig_seen;

static void sig_handler(int sig) {
    g_sig_seen = sig;
}

static void deep_stack_probe(void) {
    volatile unsigned long long buf[1024];
    buf[0] = 0x1111222233334444ULL;
    buf[1023] = 0x5555666677778888ULL;
    if (buf[0] != 0x1111222233334444ULL ||
        buf[1023] != 0x5555666677778888ULL) {
        oa_puts("fork deep stack bad\n");
        return;
    }
    oa_puts("fork deep stack ok\n");
}

int main(int argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    (void)envp;
    oa_puts("fork before\n");
    oa_puts("fork cpu ");
    oa_put_num(oa_getcpu());
    oa_puts("\n");
    long va = oa_mmap(4096);
    if (va > 0) {
        *(volatile unsigned long *)va = 0x1111UL;
    }
    volatile int value = 1;
    long pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork failed\n");
        return 1;
    }
    if (pid == 0) {
        value = 2;
        g_data_value = 2;
        g_bss_value = 7;
        if (va > 0) {
            *(volatile unsigned long *)va = 0x2222UL;
            oa_puts("fork mmap child ");
            oa_put_num((long)*(volatile unsigned long *)va);
            oa_puts("\n");
        }
        oa_puts("fork child value ");
        oa_put_num(value);
        oa_puts("\n");
        oa_puts("fork data child ");
        oa_put_num((long)g_data_value);
        oa_puts(" bss ");
        oa_put_num((long)g_bss_value);
        oa_puts("\n");
        long va2 = oa_mmap(4096);
        if (va2 > 0) {
            *(volatile unsigned long *)va2 = 0x3333UL;
        }
        oa_puts("fork mmap2 child ");
        oa_put_num(va2);
        oa_puts("\n");
        deep_stack_probe();
        char cwd[32];
        oa_syscall3(OA_SYS_GETCWD, (long)cwd, sizeof(cwd), 0);
        oa_puts("fork cwd ");
        oa_puts(cwd);
        oa_puts("\n");
        return 0;
    }
    oa_puts("fork parent value ");
    oa_put_num(value);
    oa_puts("\n");
    char cwd[32];
    oa_syscall3(OA_SYS_GETCWD, (long)cwd, sizeof(cwd), 0);
    oa_puts("fork cwd ");
    oa_puts(cwd);
    oa_puts("\n");
    long code = oa_syscall(OA_SYS_WAIT, pid);
    if (va > 0) {
        oa_puts("fork mmap parent ");
        oa_put_num((long)*(volatile unsigned long *)va);
        oa_puts("\n");
    }
    oa_puts("fork wait ");
    oa_put_num(code);
    oa_puts("\n");
    oa_puts("fork data parent ");
    oa_put_num((long)g_data_value);
    oa_puts(" bss ");
    oa_put_num((long)g_bss_value);
    oa_puts("\n");
    long pva2 = oa_mmap(4096);
    oa_puts("fork mmap2 parent ");
    oa_put_num(pva2);
    oa_puts("\n");
    deep_stack_probe();
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork code test failed\n");
        return 1;
    }
    if (pid == 0) {
        *(volatile unsigned long *)0x48000000UL = 0;
        oa_puts("fork code child survived\n");
        return 0;
    }
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork code kill ");
    oa_put_num(code);
    oa_puts("\n");
    long m = oa_mmap(8192);
    if (m <= 0) {
        oa_puts("fork mmap multi failed\n");
        return 1;
    }
    *(volatile unsigned long *)m = 0xaaaaUL;
    *(volatile unsigned long *)(m + 4096) = 0xbbbbUL;
    long mr = oa_munmap((void *)m, 8192);
    oa_puts("fork mmap multi ");
    oa_put_num(m);
    oa_puts(" unmap ");
    oa_put_num(mr);
    oa_puts("\n");
    long reuse = oa_mmap(4096);
    if (reuse > 0) {
        *(volatile unsigned long *)reuse = 0xddddUL;
        oa_munmap((void *)reuse, 4096);
    }
    oa_puts("fork mmap reuse ");
    oa_put_num(reuse);
    oa_puts("\n");
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork munmap test failed\n");
        return 1;
    }
    if (pid == 0) {
        *(volatile unsigned long *)m = 0xccccUL;
        oa_puts("fork munmap child survived\n");
        return 0;
    }
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork munmap kill ");
    oa_put_num(code);
    oa_puts("\n");
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork kill test failed\n");
        return 1;
    }
    if (pid == 0) {
        for (;;) {
            oa_syscall(6, 0);
        }
    }
    long kr = oa_kill(pid, 9);
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork kill ");
    oa_put_num(kr);
    oa_puts(" code ");
    oa_put_num(code);
    oa_puts("\n");
    for (int round = 0; round < 6; round++) {
        pid = oa_fork();
        if (pid < 0) {
            oa_puts("fork orphan failed\n");
            return 1;
        }
        if (pid == 0) {
            long g = oa_fork();
            if (g < 0) {
                oa_syscall(OA_SYS_EXIT, 1);
            }
            return 0;
        }
        oa_syscall(OA_SYS_WAIT, pid);
    }
    oa_puts("fork orphan 6 ok\n");
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork self-kill test failed\n");
        return 1;
    }
    if (pid == 0) {
        long self = oa_syscall(OA_SYS_GETPID, 0);
        oa_kill(self, 9);
        oa_puts("fork self-kill survived\n");
        return 0;
    }
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork self-kill ");
    oa_put_num(code);
    oa_puts("\n");
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork sigpipe test failed\n");
        return 1;
    }
    if (pid == 0) {
        int fds[2];
        if (oa_pipe(fds) < 0) {
            oa_syscall(OA_SYS_EXIT, 2);
        }
        oa_syscall(OA_SYS_CLOSE, fds[0]);
        oa_syscall3(OA_SYS_WRITE, fds[1], (long)"x", 1);
        oa_syscall(OA_SYS_EXIT, 3);
    }
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork sigpipe ");
    oa_put_num(code);
    oa_puts("\n");
    g_sig_seen = 0;
    long sact = oa_signal(OA_SIGUSR1, sig_handler);
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork sig test failed\n");
        return 1;
    }
    if (pid == 0) {
        while (!g_sig_seen) {
            oa_syscall(6, 0);
        }
        oa_puts("fork sig seen\n");
        return 0;
    }
    long killrc = oa_kill(pid, OA_SIGUSR1);
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork sig ");
    oa_put_num(killrc);
    oa_puts(" code ");
    oa_put_num(code);
    oa_puts(" act ");
    oa_put_num(sact);
    oa_puts("\n");
    g_sig_seen = 0;
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork sigpipe handler test failed\n");
        return 1;
    }
    if (pid == 0) {
        int pfds[2];
        if (oa_pipe(pfds) < 0) {
            oa_syscall(OA_SYS_EXIT, 2);
        }
        oa_syscall(OA_SYS_CLOSE, pfds[0]);
        oa_signal(13, sig_handler);
        long wr = oa_syscall3(OA_SYS_WRITE, pfds[1], (long)"x", 1);
        oa_puts("fork sigpipe handled ");
        oa_put_num(g_sig_seen);
        oa_puts(" ");
        oa_put_num(wr);
        oa_puts("\n");
        return g_sig_seen == 13 ? 0 : 1;
    }
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork sigpipe2 ");
    oa_put_num(code);
    oa_puts("\n");
    g_sig_seen = 0;
    oa_signal(OA_SIGUSR1, sig_handler);
    unsigned int sigmask = 1U << (OA_SIGUSR1 - 1);
    oa_sigprocmask(OA_SIG_BLOCK, sigmask);
    long self_pid = oa_syscall(OA_SYS_GETPID, 0);
    oa_kill(self_pid, OA_SIGUSR1);
    oa_puts("fork sig blocked ");
    oa_put_num(g_sig_seen);
    oa_puts("\n");
    oa_sigprocmask(OA_SIG_UNBLOCK, sigmask);
    oa_puts("fork sig unblocked ");
    oa_put_num(g_sig_seen);
    oa_puts("\n");
    oa_signal(OA_SIGUSR1, OA_SIG_DFL);
    g_sig_seen = 0;
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork eintr test failed\n");
        return 1;
    }
    if (pid == 0) {
        oa_signal(OA_SIGUSR1, sig_handler);
        int efds[2];
        if (oa_pipe(efds) < 0) {
            oa_syscall(OA_SYS_EXIT, 2);
        }
        char ch;
        long rr = oa_syscall3(OA_SYS_READ, efds[0], (long)&ch, 1);
        oa_puts("fork eintr ");
        oa_put_num(rr);
        oa_puts(" ");
        oa_put_num(g_sig_seen);
        oa_puts("\n");
        return 0;
    }
    unsigned long ebegin = (unsigned long)oa_syscall(6, 0);
    while ((unsigned long)oa_syscall(6, 0) - ebegin < 2) {
    }
    long ek = oa_kill(pid, OA_SIGUSR1);
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork eintr exit ");
    oa_put_num(code);
    oa_puts(" kill ");
    oa_put_num(ek);
    oa_puts("\n");
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork blocked kill test failed\n");
        return 1;
    }
    if (pid == 0) {
        int bfds[2];
        if (oa_pipe(bfds) < 0) {
            oa_syscall(OA_SYS_EXIT, 2);
        }
        char ch;
        oa_syscall3(OA_SYS_READ, bfds[0], (long)&ch, 1);
        oa_syscall(OA_SYS_EXIT, 0);
    }
    unsigned long bbegin = (unsigned long)oa_syscall(6, 0);
    while ((unsigned long)oa_syscall(6, 0) - bbegin < 2) {
    }
    long bk = oa_kill(pid, 15);
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork blocked kill ");
    oa_put_num(bk);
    oa_puts(" ");
    oa_put_num(code);
    oa_puts("\n");
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork stop test failed\n");
        return 1;
    }
    if (pid == 0) {
        unsigned long sbegin = (unsigned long)oa_syscall(6, 0);
        while ((unsigned long)oa_syscall(6, 0) - sbegin < 5) {
        }
        return 0;
    }
    long sk = oa_kill(pid, 19);
    long ck = oa_kill(pid, 18);
    code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("fork stop ");
    oa_put_num(sk);
    oa_puts(" cont ");
    oa_put_num(ck);
    oa_puts(" code ");
    oa_put_num(code);
    oa_puts("\n");
    long mp = oa_mmap(4096);
    if (mp > 0) {
        *(volatile unsigned long *)mp = 0x1111UL;
        oa_mprotect((void *)mp, 4096, OA_PROT_READ);
        pid = oa_fork();
        if (pid < 0) {
            oa_puts("fork mprotect test failed\n");
            return 1;
        }
        if (pid == 0) {
            *(volatile unsigned long *)mp = 0x2222UL;
            oa_puts("fork mprotect child survived\n");
            return 0;
        }
        code = oa_syscall(OA_SYS_WAIT, pid);
        oa_puts("fork mprotect kill ");
        oa_put_num(code);
        oa_puts("\n");
        oa_mprotect((void *)mp, 4096, OA_PROT_READ | OA_PROT_WRITE);
        *(volatile unsigned long *)mp = 0x3333UL;
        oa_puts("fork mprotect rw ");
        oa_put_num((long)*(volatile unsigned long *)mp);
        oa_puts("\n");
    }
    long fmfd = oa_syscall3(OA_SYS_OPEN, (long)"/filemap.txt",
                            OA_O_CREAT | OA_O_TRUNC | OA_O_WRONLY, 0);
    if (fmfd >= 0) {
        oa_syscall3(OA_SYS_WRITE, fmfd, (long)"filemap-data", 12);
        oa_syscall(OA_SYS_CLOSE, fmfd);
    }
    fmfd = oa_syscall3(OA_SYS_OPEN, (long)"/filemap.txt", OA_O_RDONLY, 0);
    long fmap = fmfd >= 0 ? oa_mmap_file((int)fmfd, 4096, 0, OA_PROT_READ) : -1;
    char fmbuf[16];
    if (fmap > 0) {
        for (int i = 0; i < 12; i++) {
            fmbuf[i] = *(volatile char *)(fmap + i);
        }
        fmbuf[12] = 0;
    } else {
        fmbuf[0] = 0;
    }
    long rwmap = fmfd >= 0
                     ? oa_mmap_file((int)fmfd, 4096, 0,
                                    OA_PROT_READ | OA_PROT_WRITE)
                     : -1;
    char rw_first = 0;
    if (rwmap > 0) {
        *(volatile char *)rwmap = 'F';
        rw_first = *(volatile char *)rwmap;
    }
    char file_first = 0;
    long rfd = oa_syscall3(OA_SYS_OPEN, (long)"/filemap.txt", OA_O_RDONLY, 0);
    if (rfd >= 0) {
        oa_syscall3(OA_SYS_READ, rfd, (long)&file_first, 1);
        oa_syscall(OA_SYS_CLOSE, rfd);
    }
    if (fmfd >= 0) {
        oa_syscall(OA_SYS_CLOSE, fmfd);
    }
    oa_puts("fork filemap ");
    oa_puts(fmbuf);
    oa_puts("\n");
    char rbuf[2] = {rw_first, 0};
    char fbuf2[2] = {file_first, 0};
    oa_puts("fork filemap rw ");
    oa_puts(rbuf);
    oa_puts(" ");
    oa_puts(fbuf2);
    oa_puts("\n");
    oa_munmap((void *)rwmap, 4096);
    oa_munmap((void *)fmap, 4096);
    long smfd = oa_syscall3(OA_SYS_OPEN, (long)"/sharedmap.txt",
                            OA_O_CREAT | OA_O_TRUNC | OA_O_WRONLY, 0);
    if (smfd >= 0) {
        oa_syscall3(OA_SYS_WRITE, smfd, (long)"shared-data", 11);
        oa_syscall(OA_SYS_CLOSE, smfd);
    }
    smfd = oa_syscall3(OA_SYS_OPEN, (long)"/sharedmap.txt", OA_O_RDWR, 0);
    long smap = smfd >= 0
                    ? oa_mmap_shared((int)smfd, 4096, 0,
                                     OA_PROT_READ | OA_PROT_WRITE)
                    : -1;
    if (smap > 0) {
        *(volatile char *)smap = 'S';
    }
    oa_munmap((void *)smap, 4096);
    if (smfd >= 0) {
        oa_syscall(OA_SYS_CLOSE, smfd);
    }
    char sfirst = 0;
    long srfd = oa_syscall3(OA_SYS_OPEN, (long)"/sharedmap.txt", OA_O_RDONLY, 0);
    if (srfd >= 0) {
        oa_syscall3(OA_SYS_READ, srfd, (long)&sfirst, 1);
        oa_syscall(OA_SYS_CLOSE, srfd);
    }
    char sbuf[2] = {sfirst, 0};
    oa_puts("fork sharedmap ");
    oa_puts(sbuf);
    oa_puts("\n");
    long mfd = oa_syscall3(OA_SYS_OPEN, (long)"/msync.txt",
                           OA_O_CREAT | OA_O_TRUNC | OA_O_WRONLY, 0);
    if (mfd >= 0) {
        oa_syscall3(OA_SYS_WRITE, mfd, (long)"msync-data", 10);
        oa_syscall(OA_SYS_CLOSE, mfd);
    }
    mfd = oa_syscall3(OA_SYS_OPEN, (long)"/msync.txt", OA_O_RDWR, 0);
    long msmap = mfd >= 0
                     ? oa_mmap_shared((int)mfd, 4096, 0,
                                      OA_PROT_READ | OA_PROT_WRITE)
                     : -1;
    if (msmap > 0) {
        *(volatile char *)msmap = 'M';
    }
    oa_msync((void *)msmap, 4096);
    char mfirst = 0;
    long mrfd = oa_syscall3(OA_SYS_OPEN, (long)"/msync.txt", OA_O_RDONLY, 0);
    if (mrfd >= 0) {
        oa_syscall3(OA_SYS_READ, mrfd, (long)&mfirst, 1);
        oa_syscall(OA_SYS_CLOSE, mrfd);
    }
    char mbuf[2] = {mfirst, 0};
    oa_puts("fork msync ");
    oa_puts(mbuf);
    oa_puts("\n");
    oa_munmap((void *)msmap, 4096);
    if (mfd >= 0) {
        oa_syscall(OA_SYS_CLOSE, mfd);
    }
    long stfd = oa_syscall3(OA_SYS_OPEN, (long)"/fstat.txt",
                            OA_O_CREAT | OA_O_TRUNC | OA_O_WRONLY, 0);
    if (stfd >= 0) {
        oa_syscall3(OA_SYS_WRITE, stfd, (long)"fstat-data", 10);
        oa_syscall(OA_SYS_CLOSE, stfd);
    }
    stfd = oa_syscall3(OA_SYS_OPEN, (long)"/fstat.txt", OA_O_RDONLY, 0);
    oa_stat_t fst = {0, 0};
    long frc = stfd >= 0 ? oa_fstat((int)stfd, &fst) : -1;
    if (stfd >= 0) {
        oa_syscall(OA_SYS_CLOSE, stfd);
    }
    oa_puts("fork fstat ");
    oa_put_num(frc);
    oa_puts(" ");
    oa_put_num(fst.type);
    oa_puts(" ");
    oa_put_num((long)fst.size);
    oa_puts("\n");
    long bfd = oa_syscall3(OA_SYS_OPEN, (long)"/ext2/BIGMAP.BIN",
                           OA_O_CREAT | OA_O_TRUNC | OA_O_WRONLY, 0);
    if (bfd >= 0) {
        char pbuf[4096];
        for (int p = 0; p < 3; p++) {
            for (int i = 0; i < 4096; i++) {
                pbuf[i] = (char)('A' + p);
            }
            oa_syscall3(8, bfd, (long)(p * 4096), 0);
            oa_syscall3(OA_SYS_WRITE, bfd, (long)pbuf, 4096);
        }
        oa_syscall(OA_SYS_CLOSE, bfd);
    }
    bfd = oa_syscall3(OA_SYS_OPEN, (long)"/ext2/BIGMAP.BIN", OA_O_RDONLY, 0);
    long bmap = bfd >= 0 ? oa_mmap_file((int)bfd, 3 * 4096, 0, OA_PROT_READ) : -1;
    char bbytes[4];
    for (int p = 0; p < 3; p++) {
        bbytes[p] = bmap > 0 ? *(volatile char *)(bmap + p * 4096) : '?';
    }
    bbytes[3] = 0;
    if (bfd >= 0) {
        oa_syscall(OA_SYS_CLOSE, bfd);
    }
    oa_puts("fork bigmap ");
    oa_puts(bbytes);
    oa_puts("\n");
    oa_munmap((void *)bmap, 3 * 4096);
    long dfd = oa_syscall3(OA_SYS_OPEN, (long)"/dup.txt",
                           OA_O_CREAT | OA_O_TRUNC | OA_O_WRONLY, 0);
    if (dfd >= 0) {
        oa_syscall3(OA_SYS_WRITE, dfd, (long)"dup-data", 8);
        oa_syscall(OA_SYS_CLOSE, dfd);
    }
    dfd = oa_syscall3(OA_SYS_OPEN, (long)"/dup.txt", OA_O_RDONLY, 0);
    long dfd2 = oa_dup((int)dfd);
    char dbuf[16];
    long dn = oa_syscall3(OA_SYS_READ, dfd2, (long)dbuf, 8);
    dbuf[dn > 0 ? dn : 0] = 0;
    oa_syscall(OA_SYS_CLOSE, dfd);
    oa_syscall(OA_SYS_CLOSE, dfd2);
    oa_puts("fork dup ");
    oa_put_num(dfd2);
    oa_puts(" ");
    oa_puts(dbuf);
    oa_puts("\n");
    dfd = oa_syscall3(OA_SYS_OPEN, (long)"/dup2.txt",
                      OA_O_CREAT | OA_O_TRUNC | OA_O_WRONLY, 0);
    pid = oa_fork();
    if (pid < 0) {
        oa_puts("fork dup2 test failed\n");
        return 1;
    }
    if (pid == 0) {
        oa_dup2((int)dfd, 1);
        oa_syscall3(OA_SYS_WRITE, 1, (long)"dup2-ok", 7);
        oa_syscall(OA_SYS_EXIT, 0);
    }
    oa_syscall(OA_SYS_WAIT, pid);
    oa_syscall(OA_SYS_CLOSE, dfd);
    dfd = oa_syscall3(OA_SYS_OPEN, (long)"/dup2.txt", OA_O_RDONLY, 0);
    char dbuf2[16];
    long dn2 = oa_syscall3(OA_SYS_READ, dfd, (long)dbuf2, 7);
    dbuf2[dn2 > 0 ? dn2 : 0] = 0;
    oa_syscall(OA_SYS_CLOSE, dfd);
    oa_puts("fork dup2 ");
    oa_puts(dbuf2);
    oa_puts("\n");
    for (int round = 1; round <= 8; round++) {
        pid = oa_fork();
        if (pid < 0) {
            oa_puts("fork stress failed\n");
            return 1;
        }
        if (pid == 0) {
            value = round;
            return 0;
        }
        oa_syscall(OA_SYS_WAIT, pid);
    }
    oa_puts("fork stress 8 ok\n");
    return 0;
}
