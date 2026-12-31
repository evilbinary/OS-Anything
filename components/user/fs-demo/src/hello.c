/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

static long oa_syscall(long nr, long arg) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = arg;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1) : "memory");
    return x0;
}

static long oa_mmap(long len) {
    register long x0 asm("x0") = 9;
    register long x1 asm("x1") = 0;
    register long x2 asm("x2") = len;
    register long x3 asm("x3") = 0;
    register long x4 asm("x4") = 0;
    register long x5 asm("x5") = -1;
    asm volatile("svc #0"
                 : "+r"(x0)
                 : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                 : "memory");
    return x0;
}

static long oa_syscall3(long nr, long a0, long a1, long a2) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}

static void print_num(long value) {
    char buf[24];
    int i = 0;
    if (value < 0) {
        buf[i++] = '-';
        value = -value;
    }
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        buf[i++] = tmp[--n];
    }
    oa_syscall3(1, 1, (long)buf, (long)i);
}

static void print_str(const char *s) {
    long n = 0;
    while (s[n]) {
        n++;
    }
    oa_syscall3(1, 1, (long)s, n);
}

static const char msg_init[] = "[init] waiting for worker\n";
static const char msg_init_fd[] = "[init] motd fd ";
static const char msg_init_cd[] = "[init] chdir /tmp ";
static const char msg_init_cwd[] = "cwd ";
static const char msg_init_cwd2[] = "[init] cwd after worker ";
static const char msg_init_motd[] = "[init] motd: ";
static const char msg_wait_done[] = "[init] worker exit code ";
static const char msg_worker[] = "[worker] exit code 42\n";
static const char msg_hello[] = "hello from posix\n";
static const char msg_hello_fd[] = "[worker] hello fd ";
static const char msg_vfs[] = "[worker] vfs create/write/seek/read\n";
static const char msg_readback[] = "[worker] read back: ";
static const char msg_stat[] = "[worker] stat type ";
static const char msg_size[] = " size ";
static const char msg_append[] = "[worker] append size ";
static const char msg_excl[] = "[worker] excl ";
static const char msg_dir[] = "[worker] dir type ";
static const char msg_entry[] = "[worker] dir entry ";
static const char msg_unlink[] = "[worker] unlink ";
static const char msg_reopen[] = " reopen ";
static const char msg_rmdir[] = "[worker] rmdir ";
static const char msg_gone[] = " gone ";
static const char msg_mkdir[] = "[worker] mkdir ";
static const char msg_work[] = "[worker] mkdir work ";
static const char msg_cwd[] = "[worker] cwd ";
static const char msg_relstat[] = "[worker] rel stat ";
static const char msg_relunlink[] = "[worker] rel unlink ";
static const char msg_rmcwd[] = "[worker] rmdir cwd ";
static const char msg_cdup[] = "[worker] cwd up ";
static const char msg_rmwork[] = " rmdir work ";
static const char msg_cwdhome[] = "[worker] cwd home ";
static const char msg_persist[] = "[worker] persist ";
static const char msg_mnt_hello[] = "[worker] mnt hello: ";
static const char msg_mnt_stat[] = "[worker] mnt stat type ";
static const char msg_mnt_entry[] = "[worker] mnt entry ";
static const char msg_mnt_note[] = "[worker] mnt note: ";
static const char msg_mnt_unlink[] = "[worker] mnt unlink ";
static const char msg_mnt_gone[] = " gone ";
static const char msg_mnt_persist[] = "[worker] mnt persist ";
static const char msg_mnt_rel[] = "[worker] mnt rel: ";
static const char msg_mnt_back[] = "[worker] mnt back ";
static const char msg_cwd_mid[] = "cwd ";
static const char msg_fat_hello[] = "[worker] fat hello: ";
static const char msg_fat_long[] = "[worker] fat long: ";
static const char msg_fat_entry[] = "[worker] fat entry ";
static const char msg_fat_note[] = "[worker] fat note: ";
static const char msg_fat_persist[] = "[worker] fat persist ";
static const char msg_fat_unlink[] = "[worker] fat unlink ";
static const char msg_fat_mkdir[] = "[worker] fat mkdir ";
static const char msg_fat_lfn[] = "[worker] fat lfn: ";
static const char msg_fat_lfn_entries[] = "[worker] fat dir entries ";
static const char msg_fat_lfn_done[] = "[worker] fat dir done ";
static const char msg_ext2_hello[] = "[worker] ext2 hello: ";
static const char msg_ext2_big[] = "[worker] ext2 big: ";
static const char msg_ext2_big_size[] = "[worker] ext2 big size ";
static const char msg_ext2_entry[] = "[worker] ext2 entry ";
static const char msg_ext2_note[] = "[worker] ext2 note: ";
static const char msg_ext2_persist[] = "[worker] ext2 persist ";
static const char msg_ext2_unlink[] = "[worker] ext2 unlink ";
static const char msg_ext2_mkdir[] = "[worker] ext2 mkdir ";
static const char msg_ext2_grow[] = "[worker] ext2 dir grow ";
static const char msg_ext2_grow_entries[] = "[worker] ext2 dir entries ";
static const char msg_ext2_grow_done[] = "[worker] ext2 dir done ";
static const char msg_ext2_huge[] = "[worker] ext2 huge: ";
static const char msg_ext2_huge_write[] = "[worker] ext2 huge write: ";
static const char msg_ext2_huge_size[] = "[worker] ext2 huge size ";
static const char msg_large_io[] = "[worker] large io ";
static const char msg_mnt_mkdir[] = "[worker] mnt mkdir ";
static const char msg_mnt_dirtype[] = " type ";
static const char msg_mnt_rmdir[] = " rmdir ";
static const char msg_mnt_chdir[] = "[worker] mnt chdir ";
static const char vfs_payload[] = "vfs writable ramfs\n";
static const char note_payload[] = "relative path\n";

typedef struct {
    int type;
    unsigned long size;
} oa_stat_t;

typedef struct {
    int type;
    char name[512];
} oa_dirent_t;

int main(int argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    (void)envp;
    long pid = oa_syscall(39, 0);

    if (pid == 1) {
        long mfd = oa_syscall3(3, (long)"/motd", 0, 0);
        oa_syscall3(1, 1, (long)msg_init_fd, sizeof(msg_init_fd) - 1);
        print_num(mfd);
        oa_syscall3(1, 1, (long)"\n", 1);

        long icd = oa_syscall(15, (long)"/tmp");
        char icwd[64];
        oa_syscall3(16, (long)icwd, sizeof(icwd), 0);
        oa_syscall3(1, 1, (long)msg_init_cd, sizeof(msg_init_cd) - 1);
        print_num(icd);
        oa_syscall3(1, 1, (long)" ", 1);
        oa_syscall3(1, 1, (long)msg_init_cwd, sizeof(msg_init_cwd) - 1);
        print_str(icwd);
        oa_syscall3(1, 1, (long)"\n", 1);

        oa_syscall3(1, 1, (long)msg_init, sizeof(msg_init) - 1);
        long code = oa_syscall(7, 0);
        oa_syscall3(1, 1, (long)msg_wait_done, sizeof(msg_wait_done) - 1);
        print_num(code);
        oa_syscall3(1, 1, (long)"\n", 1);

        char icwd2[64];
        oa_syscall3(16, (long)icwd2, sizeof(icwd2), 0);
        oa_syscall3(1, 1, (long)msg_init_cwd2, sizeof(msg_init_cwd2) - 1);
        print_str(icwd2);
        oa_syscall3(1, 1, (long)"\n", 1);

        if (mfd >= 3) {
            char mbuf[64];
            long mn = oa_syscall3(4, mfd, (long)mbuf, 63);
            if (mn > 0) {
                mbuf[mn] = 0;
                oa_syscall3(1, 1, (long)msg_init_motd, sizeof(msg_init_motd) - 1);
                print_str(mbuf);
            }
            oa_syscall(5, mfd);
        }
        oa_syscall(60, 0);
        for (;;) {
        }
    }

    oa_syscall3(1, 1, (long)msg_hello, sizeof(msg_hello) - 1);

    long fd = oa_syscall3(3, (long)"/hello.txt", 0, 0);
    oa_syscall3(1, 1, (long)msg_hello_fd, sizeof(msg_hello_fd) - 1);
    print_num(fd);
    oa_syscall3(1, 1, (long)"\n", 1);
    char buf[64];
    long n = oa_syscall3(4, fd, (long)buf, 63);
    if (n > 0) {
        buf[n] = 0;
        oa_syscall3(1, 1, (long)buf, n);
    }
    oa_syscall(5, fd);

    long made = oa_syscall(11, (long)"/tmp/logs");
    oa_syscall3(1, 1, (long)msg_mkdir, sizeof(msg_mkdir) - 1);
    print_num(made);
    oa_syscall3(1, 1, (long)"\n", 1);

    oa_syscall3(1, 1, (long)msg_vfs, sizeof(msg_vfs) - 1);
    long fdw = oa_syscall3(3, (long)"/tmp/demo.txt", 2 | 64 | 512, 0);
    if (fdw >= 3) {
        oa_syscall3(1, fdw, (long)vfs_payload, sizeof(vfs_payload) - 1);
        long lr = oa_syscall3(8, fdw, 0, 0);
        char fbuf[64];
        long fn = oa_syscall3(4, fdw, (long)fbuf, 63);
        if (lr == 0 && fn > 0) {
            oa_syscall3(1, 1, (long)msg_readback, sizeof(msg_readback) - 1);
            oa_syscall3(1, 1, (long)fbuf, fn);
        }
        oa_syscall(5, fdw);
    }

    oa_stat_t st;
    long src = oa_syscall3(12, (long)"/tmp/demo.txt", (long)&st, 0);
    oa_syscall3(1, 1, (long)msg_stat, sizeof(msg_stat) - 1);
    print_num(src == 0 ? st.type : src);
    oa_syscall3(1, 1, (long)msg_size, sizeof(msg_size) - 1);
    print_num(src == 0 ? (long)st.size : -1);
    oa_syscall3(1, 1, (long)"\n", 1);

    long fda = oa_syscall3(3, (long)"/tmp/demo.txt", 1 | 1024, 0);
    if (fda >= 3) {
        oa_syscall3(1, fda, (long)"!", 1);
        oa_syscall(5, fda);
    }
    oa_stat_t sta;
    oa_syscall3(12, (long)"/tmp/demo.txt", (long)&sta, 0);
    oa_syscall3(1, 1, (long)msg_append, sizeof(msg_append) - 1);
    print_num((long)sta.size);
    oa_syscall3(1, 1, (long)"\n", 1);

    long ex = oa_syscall3(3, (long)"/tmp/demo.txt", 2 | 64 | 128, 0);
    oa_syscall3(1, 1, (long)msg_excl, sizeof(msg_excl) - 1);
    print_num(ex);
    oa_syscall3(1, 1, (long)"\n", 1);

    oa_stat_t stdir;
    oa_syscall3(12, (long)"/tmp/logs", (long)&stdir, 0);
    oa_syscall3(1, 1, (long)msg_dir, sizeof(msg_dir) - 1);
    print_num((long)stdir.type);
    oa_syscall3(1, 1, (long)"\n", 1);

    long dfd = oa_syscall3(3, (long)"/tmp", 0, 0);
    if (dfd >= 3) {
        oa_dirent_t entries[4];
        long dn = oa_syscall3(13, dfd, (long)entries, (long)sizeof(entries));
        long count = dn > 0 ? dn / (long)sizeof(oa_dirent_t) : 0;
        for (long i = 0; i < count; i++) {
            oa_syscall3(1, 1, (long)msg_entry, sizeof(msg_entry) - 1);
            print_num(entries[i].type);
            oa_syscall3(1, 1, (long)" ", 1);
            print_str(entries[i].name);
            oa_syscall3(1, 1, (long)"\n", 1);
        }
        oa_syscall(5, dfd);
    }

    long rmd = oa_syscall(14, (long)"/tmp/logs");
    oa_stat_t gone;
    long gr = oa_syscall3(12, (long)"/tmp/logs", (long)&gone, 0);
    oa_syscall3(1, 1, (long)msg_rmdir, sizeof(msg_rmdir) - 1);
    print_num(rmd);
    oa_syscall3(1, 1, (long)msg_gone, sizeof(msg_gone) - 1);
    print_num(gr);
    oa_syscall3(1, 1, (long)"\n", 1);

    long un = oa_syscall(10, (long)"/tmp/demo.txt");
    oa_syscall3(1, 1, (long)msg_unlink, sizeof(msg_unlink) - 1);
    print_num(un);
    long reopened = oa_syscall3(3, (long)"/tmp/demo.txt", 0, 0);
    oa_syscall3(1, 1, (long)msg_reopen, sizeof(msg_reopen) - 1);
    print_num(reopened);
    oa_syscall3(1, 1, (long)"\n", 1);

    long made_work = oa_syscall(11, (long)"/tmp/work");
    oa_syscall3(1, 1, (long)msg_work, sizeof(msg_work) - 1);
    print_num(made_work);
    oa_syscall3(1, 1, (long)"\n", 1);

    oa_syscall(15, (long)"/tmp/work");
    char wcwd[64];
    oa_syscall3(16, (long)wcwd, sizeof(wcwd), 0);
    oa_syscall3(1, 1, (long)msg_cwd, sizeof(msg_cwd) - 1);
    print_str(wcwd);
    oa_syscall3(1, 1, (long)"\n", 1);

    long nfd = oa_syscall3(3, (long)"note.txt", 2 | 64 | 512, 0);
    if (nfd >= 3) {
        oa_syscall3(1, nfd, (long)note_payload, sizeof(note_payload) - 1);
        oa_syscall(5, nfd);
    }
    oa_stat_t nst;
    long nsrc = oa_syscall3(12, (long)"note.txt", (long)&nst, 0);
    oa_syscall3(1, 1, (long)msg_relstat, sizeof(msg_relstat) - 1);
    print_num(nsrc == 0 ? nst.type : nsrc);
    oa_syscall3(1, 1, (long)msg_size, sizeof(msg_size) - 1);
    print_num(nsrc == 0 ? (long)nst.size : -1);
    oa_syscall3(1, 1, (long)"\n", 1);

    long nun = oa_syscall(10, (long)"note.txt");
    oa_syscall3(1, 1, (long)msg_relunlink, sizeof(msg_relunlink) - 1);
    print_num(nun);
    oa_syscall3(1, 1, (long)"\n", 1);

    long busy = oa_syscall(14, (long)"/tmp/work");
    oa_syscall3(1, 1, (long)msg_rmcwd, sizeof(msg_rmcwd) - 1);
    print_num(busy);
    oa_syscall3(1, 1, (long)"\n", 1);

    oa_syscall(15, (long)"..");
    char wcwd2[64];
    oa_syscall3(16, (long)wcwd2, sizeof(wcwd2), 0);
    long rmwork = oa_syscall(14, (long)"work");
    oa_syscall3(1, 1, (long)msg_cdup, sizeof(msg_cdup) - 1);
    print_str(wcwd2);
    oa_syscall3(1, 1, (long)msg_rmwork, sizeof(msg_rmwork) - 1);
    print_num(rmwork);
    oa_syscall3(1, 1, (long)"\n", 1);

    oa_syscall(15, (long)"/");
    char wcwd3[64];
    oa_syscall3(16, (long)wcwd3, sizeof(wcwd3), 0);
    oa_syscall3(1, 1, (long)msg_cwdhome, sizeof(msg_cwdhome) - 1);
    print_str(wcwd3);
    oa_syscall3(1, 1, (long)"\n", 1);

    long pfd = oa_syscall3(3, (long)"/persist.bin", 2 | 64, 0);
    if (pfd >= 3) {
        unsigned int counter = 0;
        long pn = oa_syscall3(4, pfd, (long)&counter, 4);
        if (pn != 4) {
            counter = 0;
        }
        counter++;
        oa_syscall3(8, pfd, 0, 0);
        oa_syscall3(1, pfd, (long)&counter, 4);
        oa_syscall(5, pfd);
        oa_syscall3(1, 1, (long)msg_persist, sizeof(msg_persist) - 1);
        print_num(counter);
        oa_syscall3(1, 1, (long)"\n", 1);
    }

    long mntfd = oa_syscall3(3, (long)"/mnt/hello.txt", 0, 0);
    if (mntfd >= 3) {
        char mbuf[64];
        long mn = oa_syscall3(4, mntfd, (long)mbuf, 63);
        if (mn > 0) {
            oa_syscall3(1, 1, (long)msg_mnt_hello, sizeof(msg_mnt_hello) - 1);
            oa_syscall3(1, 1, (long)mbuf, mn);
        }
        oa_syscall(5, mntfd);
    }

    oa_stat_t mst;
    long msrc = oa_syscall3(12, (long)"/mnt/hello.txt", (long)&mst, 0);
    oa_syscall3(1, 1, (long)msg_mnt_stat, sizeof(msg_mnt_stat) - 1);
    print_num(msrc == 0 ? mst.type : msrc);
    oa_syscall3(1, 1, (long)msg_size, sizeof(msg_size) - 1);
    print_num(msrc == 0 ? (long)mst.size : -1);
    oa_syscall3(1, 1, (long)"\n", 1);

    long mdir = oa_syscall3(3, (long)"/mnt", 0, 0);
    if (mdir >= 3) {
        oa_dirent_t ments[4];
        long mdn = oa_syscall3(13, mdir, (long)ments, (long)sizeof(ments));
        long mcount = mdn > 0 ? mdn / (long)sizeof(oa_dirent_t) : 0;
        for (long i = 0; i < mcount; i++) {
            oa_syscall3(1, 1, (long)msg_mnt_entry, sizeof(msg_mnt_entry) - 1);
            print_num(ments[i].type);
            oa_syscall3(1, 1, (long)" ", 1);
            print_str(ments[i].name);
            oa_syscall3(1, 1, (long)"\n", 1);
        }
        oa_syscall(5, mdir);
    }

    long wfd = oa_syscall3(3, (long)"/mnt/note.txt", 2 | 64 | 512, 0);
    if (wfd >= 3) {
        oa_syscall3(1, wfd, (long)"oafs2 writable\n", 15);
        oa_syscall3(8, wfd, 0, 0);
        char wbuf[64];
        long wn = oa_syscall3(4, wfd, (long)wbuf, 63);
        if (wn > 0) {
            oa_syscall3(1, 1, (long)msg_mnt_note, sizeof(msg_mnt_note) - 1);
            oa_syscall3(1, 1, (long)wbuf, wn);
        }
        oa_syscall(5, wfd);
    }

    long wun = oa_syscall(10, (long)"/mnt/note.txt");
    oa_stat_t wgst;
    long wg = oa_syscall3(12, (long)"/mnt/note.txt", (long)&wgst, 0);
    oa_syscall3(1, 1, (long)msg_mnt_unlink, sizeof(msg_mnt_unlink) - 1);
    print_num(wun);
    oa_syscall3(1, 1, (long)msg_mnt_gone, sizeof(msg_mnt_gone) - 1);
    print_num(wg);
    oa_syscall3(1, 1, (long)"\n", 1);

    long dpfd = oa_syscall3(3, (long)"/mnt/persist.bin", 2 | 64, 0);
    if (dpfd >= 3) {
        unsigned int dcounter = 0;
        long dpn = oa_syscall3(4, dpfd, (long)&dcounter, 4);
        if (dpn != 4) {
            dcounter = 0;
        }
        dcounter++;
        oa_syscall3(8, dpfd, 0, 0);
        oa_syscall3(1, dpfd, (long)&dcounter, 4);
        oa_syscall(5, dpfd);
        oa_syscall3(1, 1, (long)msg_mnt_persist, sizeof(msg_mnt_persist) - 1);
        print_num(dcounter);
        oa_syscall3(1, 1, (long)"\n", 1);
    }

    long dmk = oa_syscall(11, (long)"/mnt/dir");
    oa_stat_t dstat;
    oa_syscall3(12, (long)"/mnt/dir", (long)&dstat, 0);
    long drm = oa_syscall(14, (long)"/mnt/dir");
    oa_stat_t dgone;
    long dg = oa_syscall3(12, (long)"/mnt/dir", (long)&dgone, 0);
    oa_syscall3(1, 1, (long)msg_mnt_mkdir, sizeof(msg_mnt_mkdir) - 1);
    print_num(dmk);
    oa_syscall3(1, 1, (long)msg_mnt_dirtype, sizeof(msg_mnt_dirtype) - 1);
    print_num((long)dstat.type);
    oa_syscall3(1, 1, (long)msg_mnt_rmdir, sizeof(msg_mnt_rmdir) - 1);
    print_num(drm);
    oa_syscall3(1, 1, (long)msg_mnt_gone, sizeof(msg_mnt_gone) - 1);
    print_num(dg);
    oa_syscall3(1, 1, (long)"\n", 1);

    long mcd = oa_syscall(15, (long)"/mnt");
    char mcwd[64];
    oa_syscall3(16, (long)mcwd, sizeof(mcwd), 0);
    oa_syscall3(1, 1, (long)msg_mnt_chdir, sizeof(msg_mnt_chdir) - 1);
    print_num(mcd);
    oa_syscall3(1, 1, (long)" ", 1);
    oa_syscall3(1, 1, (long)msg_cwd_mid, sizeof(msg_cwd_mid) - 1);
    print_str(mcwd);
    oa_syscall3(1, 1, (long)"\n", 1);

    long mrel = oa_syscall3(3, (long)"hello.txt", 0, 0);
    if (mrel >= 3) {
        char rbuf[64];
        long rn = oa_syscall3(4, mrel, (long)rbuf, 63);
        if (rn > 0) {
            oa_syscall3(1, 1, (long)msg_mnt_rel, sizeof(msg_mnt_rel) - 1);
            oa_syscall3(1, 1, (long)rbuf, rn);
        }
        oa_syscall(5, mrel);
    }

    oa_syscall(15, (long)"..");
    char mcwd2[64];
    oa_syscall3(16, (long)mcwd2, sizeof(mcwd2), 0);
    oa_syscall3(1, 1, (long)msg_mnt_back, sizeof(msg_mnt_back) - 1);
    print_str(mcwd2);
    oa_syscall3(1, 1, (long)"\n", 1);

    long fatfd = oa_syscall3(3, (long)"/fat/hello.txt", 0, 0);
    if (fatfd >= 3) {
        char fbuf[64];
        long fn = oa_syscall3(4, fatfd, (long)fbuf, 63);
        if (fn > 0) {
            oa_syscall3(1, 1, (long)msg_fat_hello, sizeof(msg_fat_hello) - 1);
            oa_syscall3(1, 1, (long)fbuf, fn);
        }
        oa_syscall(5, fatfd);
    }
    long fatlong = oa_syscall3(3, (long)"/fat/Long File Name.txt", 0, 0);
    if (fatlong >= 3) {
        char lbuf[64];
        long ln = oa_syscall3(4, fatlong, (long)lbuf, 63);
        if (ln > 0) {
            oa_syscall3(1, 1, (long)msg_fat_long, sizeof(msg_fat_long) - 1);
            oa_syscall3(1, 1, (long)lbuf, ln);
        }
        oa_syscall(5, fatlong);
    }
    long fatdir = oa_syscall3(3, (long)"/fat", 0, 0);
    if (fatdir >= 3) {
        oa_dirent_t fents[4];
        long fdn = oa_syscall3(13, fatdir, (long)fents, (long)sizeof(fents));
        long fcount = fdn > 0 ? fdn / (long)sizeof(oa_dirent_t) : 0;
        for (long i = 0; i < fcount; i++) {
            oa_syscall3(1, 1, (long)msg_fat_entry, sizeof(msg_fat_entry) - 1);
            print_num(fents[i].type);
            oa_syscall3(1, 1, (long)" ", 1);
            print_str(fents[i].name);
            oa_syscall3(1, 1, (long)"\n", 1);
        }
        oa_syscall(5, fatdir);
    }
    long fatw = oa_syscall3(3, (long)"/fat/NOTE.TXT", 2 | 64 | 512, 0);
    if (fatw >= 3) {
        oa_syscall3(1, fatw, (long)"fat writable\n", 13);
        oa_syscall3(8, fatw, 0, 0);
        char fwbuf[64];
        long fwn = oa_syscall3(4, fatw, (long)fwbuf, 63);
        if (fwn > 0) {
            oa_syscall3(1, 1, (long)msg_fat_note, sizeof(msg_fat_note) - 1);
            oa_syscall3(1, 1, (long)fwbuf, fwn);
        }
        oa_syscall(5, fatw);
    }

    long fun = oa_syscall(10, (long)"/fat/NOTE.TXT");
    oa_stat_t fgst;
    long fg = oa_syscall3(12, (long)"/fat/NOTE.TXT", (long)&fgst, 0);
    oa_syscall3(1, 1, (long)msg_fat_unlink, sizeof(msg_fat_unlink) - 1);
    print_num(fun);
    oa_syscall3(1, 1, (long)msg_mnt_gone, sizeof(msg_mnt_gone) - 1);
    print_num(fg);
    oa_syscall3(1, 1, (long)"\n", 1);

    long fpf = oa_syscall3(3, (long)"/fat/PERSIST.BIN", 2 | 64, 0);
    if (fpf >= 3) {
        unsigned int fcount = 0;
        long fpn = oa_syscall3(4, fpf, (long)&fcount, 4);
        if (fpn != 4) {
            fcount = 0;
        }
        fcount++;
        oa_syscall3(8, fpf, 0, 0);
        oa_syscall3(1, fpf, (long)&fcount, 4);
        oa_syscall(5, fpf);
        oa_syscall3(1, 1, (long)msg_fat_persist, sizeof(msg_fat_persist) - 1);
        print_num(fcount);
        oa_syscall3(1, 1, (long)"\n", 1);
    }

    long fmk = oa_syscall(11, (long)"/fat/DIR");
    oa_stat_t fdst;
    oa_syscall3(12, (long)"/fat/DIR", (long)&fdst, 0);
    long frm = oa_syscall(14, (long)"/fat/DIR");
    oa_stat_t fdg;
    long fdgv = oa_syscall3(12, (long)"/fat/DIR", (long)&fdg, 0);
    oa_syscall3(1, 1, (long)msg_fat_mkdir, sizeof(msg_fat_mkdir) - 1);
    print_num(fmk);
    oa_syscall3(1, 1, (long)msg_mnt_dirtype, sizeof(msg_mnt_dirtype) - 1);
    print_num((long)fdst.type);
    oa_syscall3(1, 1, (long)msg_mnt_rmdir, sizeof(msg_mnt_rmdir) - 1);
    print_num(frm);
    oa_syscall3(1, 1, (long)msg_mnt_gone, sizeof(msg_mnt_gone) - 1);
    print_num(fdgv);
    oa_syscall3(1, 1, (long)"\n", 1);

    long lfnfd = oa_syscall3(3, (long)"/fat/Long Created Name.txt", 2 | 64 | 512, 0);
    if (lfnfd >= 3) {
        oa_syscall3(1, lfnfd, (long)"fat lfn writable\n", 17);
        oa_syscall(5, lfnfd);
    }
    long lfnrd = oa_syscall3(3, (long)"/fat/Long Created Name.txt", 0, 0);
    if (lfnrd >= 3) {
        char lbuf[64];
        long ln = oa_syscall3(4, lfnrd, (long)lbuf, 63);
        if (ln > 0) {
            oa_syscall3(1, 1, (long)msg_fat_lfn, sizeof(msg_fat_lfn) - 1);
            oa_syscall3(1, 1, (long)lbuf, ln);
        }
        oa_syscall(5, lfnrd);
    }
    oa_syscall(10, (long)"/fat/Long Created Name.txt");

    long ldir = oa_syscall(11, (long)"/fat/Long Directory Name");
    oa_stat_t ldst;
    oa_syscall3(12, (long)"/fat/Long Directory Name", (long)&ldst, 0);
    long ldirrm = oa_syscall(14, (long)"/fat/Long Directory Name");
    oa_syscall3(1, 1, (long)msg_fat_mkdir, sizeof(msg_fat_mkdir) - 1);
    print_num(ldir);
    oa_syscall3(1, 1, (long)msg_mnt_dirtype, sizeof(msg_mnt_dirtype) - 1);
    print_num((long)ldst.type);
    oa_syscall3(1, 1, (long)msg_mnt_rmdir, sizeof(msg_mnt_rmdir) - 1);
    print_num(ldirrm);
    oa_syscall3(1, 1, (long)"\n", 1);

    long fmany = oa_syscall(11, (long)"/fat/MANY");
    static const char fat_prefix[] = "/fat/MANY/fatlongfilename";
    char fatpath[64];
    int fprefix = 0;
    while (fat_prefix[fprefix]) {
        fatpath[fprefix] = fat_prefix[fprefix];
        fprefix++;
    }
    int fat_created = 0;
    for (int i = 0; i < 40; i++) {
        int v = i;
        fatpath[fprefix + 0] = (char)('0' + (v / 10) % 10);
        fatpath[fprefix + 1] = (char)('0' + v % 10);
        fatpath[fprefix + 2] = '.';
        fatpath[fprefix + 3] = 't';
        fatpath[fprefix + 4] = 'x';
        fatpath[fprefix + 5] = 't';
        fatpath[fprefix + 6] = 0;
        long fd = oa_syscall3(3, (long)fatpath, 2 | 64, 0);
        if (fd >= 3) {
            oa_syscall(5, fd);
            fat_created++;
        }
    }
    oa_syscall3(1, 1, (long)msg_fat_lfn_entries, sizeof(msg_fat_lfn_entries) - 1);
    print_num(fat_created);
    oa_syscall3(1, 1, (long)"\n", 1);

    long fmdir = oa_syscall3(3, (long)"/fat/MANY", 0, 0);
    int fat_entries = 0;
    if (fmdir >= 3) {
        oa_dirent_t fents2[8];
        for (;;) {
            long fn2 = oa_syscall3(13, fmdir, (long)fents2, (long)sizeof(fents2));
            if (fn2 <= 0) {
                break;
            }
            fat_entries += (int)(fn2 / (long)sizeof(oa_dirent_t));
        }
        oa_syscall(5, fmdir);
    }
    oa_syscall3(1, 1, (long)msg_fat_lfn_entries, sizeof(msg_fat_lfn_entries) - 1);
    print_num(fat_entries);
    oa_syscall3(1, 1, (long)"\n", 1);

    for (int i = 0; i < 40; i++) {
        int v = i;
        fatpath[fprefix + 0] = (char)('0' + (v / 10) % 10);
        fatpath[fprefix + 1] = (char)('0' + v % 10);
        fatpath[fprefix + 2] = '.';
        fatpath[fprefix + 3] = 't';
        fatpath[fprefix + 4] = 'x';
        fatpath[fprefix + 5] = 't';
        fatpath[fprefix + 6] = 0;
        oa_syscall(10, (long)fatpath);
    }
    long fmanyrm = oa_syscall(14, (long)"/fat/MANY");
    oa_syscall3(1, 1, (long)msg_fat_lfn_done, sizeof(msg_fat_lfn_done) - 1);
    print_num(fmanyrm);
    oa_syscall3(1, 1, (long)"\n", 1);
    (void)fmany;

    long extfd = oa_syscall3(3, (long)"/ext2/hello.txt", 0, 0);
    if (extfd >= 3) {
        char ebuf[64];
        long en = oa_syscall3(4, extfd, (long)ebuf, 63);
        if (en > 0) {
            oa_syscall3(1, 1, (long)msg_ext2_hello, sizeof(msg_ext2_hello) - 1);
            oa_syscall3(1, 1, (long)ebuf, en);
        }
        oa_syscall(5, extfd);
    }
    long extbig = oa_syscall3(3, (long)"/ext2/big.bin", 0, 0);
    if (extbig >= 3) {
        char bbuf[64];
        long bn = oa_syscall3(4, extbig, (long)bbuf, 63);
        if (bn > 0) {
            oa_syscall3(1, 1, (long)msg_ext2_big, sizeof(msg_ext2_big) - 1);
            oa_syscall3(1, 1, (long)bbuf, bn);
            oa_syscall3(1, 1, (long)"\n", 1);
        }
        oa_syscall(5, extbig);
        oa_stat_t bst;
        oa_syscall3(12, (long)"/ext2/big.bin", (long)&bst, 0);
        oa_syscall3(1, 1, (long)msg_ext2_big_size, sizeof(msg_ext2_big_size) - 1);
        print_num((long)bst.size);
        oa_syscall3(1, 1, (long)"\n", 1);
    }
    long extdir = oa_syscall3(3, (long)"/ext2", 0, 0);
    if (extdir >= 3) {
        oa_dirent_t eents[4];
        long edn = oa_syscall3(13, extdir, (long)eents, (long)sizeof(eents));
        long ecount = edn > 0 ? edn / (long)sizeof(oa_dirent_t) : 0;
        for (long i = 0; i < ecount; i++) {
            oa_syscall3(1, 1, (long)msg_ext2_entry, sizeof(msg_ext2_entry) - 1);
            print_num(eents[i].type);
            oa_syscall3(1, 1, (long)" ", 1);
            print_str(eents[i].name);
            oa_syscall3(1, 1, (long)"\n", 1);
        }
        oa_syscall(5, extdir);
    }
    long extw = oa_syscall3(3, (long)"/ext2/NOTE.TXT", 2 | 64 | 512, 0);
    if (extw >= 3) {
        oa_syscall3(1, extw, (long)"ext2 writable\n", 14);
        oa_syscall3(8, extw, 0, 0);
        char ewbuf[64];
        long ewn = oa_syscall3(4, extw, (long)ewbuf, 63);
        if (ewn > 0) {
            oa_syscall3(1, 1, (long)msg_ext2_note, sizeof(msg_ext2_note) - 1);
            oa_syscall3(1, 1, (long)ewbuf, ewn);
        }
        oa_syscall(5, extw);
    }

    long eun = oa_syscall(10, (long)"/ext2/NOTE.TXT");
    oa_stat_t egst;
    long eg = oa_syscall3(12, (long)"/ext2/NOTE.TXT", (long)&egst, 0);
    oa_syscall3(1, 1, (long)msg_ext2_unlink, sizeof(msg_ext2_unlink) - 1);
    print_num(eun);
    oa_syscall3(1, 1, (long)msg_mnt_gone, sizeof(msg_mnt_gone) - 1);
    print_num(eg);
    oa_syscall3(1, 1, (long)"\n", 1);

    long epf = oa_syscall3(3, (long)"/ext2/PERSIST.BIN", 2 | 64, 0);
    if (epf >= 3) {
        unsigned int ecount = 0;
        long epn = oa_syscall3(4, epf, (long)&ecount, 4);
        if (epn != 4) {
            ecount = 0;
        }
        ecount++;
        oa_syscall3(8, epf, 0, 0);
        oa_syscall3(1, epf, (long)&ecount, 4);
        oa_syscall(5, epf);
        oa_syscall3(1, 1, (long)msg_ext2_persist, sizeof(msg_ext2_persist) - 1);
        print_num(ecount);
        oa_syscall3(1, 1, (long)"\n", 1);
    }

    long emk = oa_syscall(11, (long)"/ext2/DIR");
    oa_stat_t edst;
    oa_syscall3(12, (long)"/ext2/DIR", (long)&edst, 0);
    long erm = oa_syscall(14, (long)"/ext2/DIR");
    oa_stat_t edg;
    long edgv = oa_syscall3(12, (long)"/ext2/DIR", (long)&edg, 0);
    oa_syscall3(1, 1, (long)msg_ext2_mkdir, sizeof(msg_ext2_mkdir) - 1);
    print_num(emk);
    oa_syscall3(1, 1, (long)msg_mnt_dirtype, sizeof(msg_mnt_dirtype) - 1);
    print_num((long)edst.type);
    oa_syscall3(1, 1, (long)msg_mnt_rmdir, sizeof(msg_mnt_rmdir) - 1);
    print_num(erm);
    oa_syscall3(1, 1, (long)msg_mnt_gone, sizeof(msg_mnt_gone) - 1);
    print_num(edgv);
    oa_syscall3(1, 1, (long)"\n", 1);

    long grow = oa_syscall(11, (long)"/ext2/MANY");
    oa_syscall3(1, 1, (long)msg_ext2_grow, sizeof(msg_ext2_grow) - 1);
    print_num(grow);
    oa_syscall3(1, 1, (long)"\n", 1);

    static const char grow_prefix[] = "/ext2/MANY/verylongfilenameabcdefghijkl";
    char growpath[64];
    int prefix_len = 0;
    while (grow_prefix[prefix_len]) {
        growpath[prefix_len] = grow_prefix[prefix_len];
        prefix_len++;
    }
    int created = 0;
    for (int i = 0; i < 104; i++) {
        int v = i;
        growpath[prefix_len + 0] = (char)('0' + (v / 100) % 10);
        growpath[prefix_len + 1] = (char)('0' + (v / 10) % 10);
        growpath[prefix_len + 2] = (char)('0' + v % 10);
        growpath[prefix_len + 3] = 0;
        long fd = oa_syscall3(3, (long)growpath, 2 | 64, 0);
        if (fd >= 3) {
            oa_syscall(5, fd);
            created++;
        }
    }
    oa_syscall3(1, 1, (long)msg_ext2_grow_entries, sizeof(msg_ext2_grow_entries) - 1);
    print_num(created);
    oa_syscall3(1, 1, (long)"\n", 1);

    long growdir = oa_syscall3(3, (long)"/ext2/MANY", 0, 0);
    int entries = 0;
    if (growdir >= 3) {
        oa_dirent_t gents[8];
        for (;;) {
            long gn = oa_syscall3(13, growdir, (long)gents, (long)sizeof(gents));
            if (gn <= 0) {
                break;
            }
            entries += (int)(gn / (long)sizeof(oa_dirent_t));
        }
        oa_syscall(5, growdir);
    }
    oa_syscall3(1, 1, (long)msg_ext2_grow_entries, sizeof(msg_ext2_grow_entries) - 1);
    print_num(entries);
    oa_syscall3(1, 1, (long)"\n", 1);

    for (int i = 0; i < 104; i++) {
        int v = i;
        growpath[prefix_len + 0] = (char)('0' + (v / 100) % 10);
        growpath[prefix_len + 1] = (char)('0' + (v / 10) % 10);
        growpath[prefix_len + 2] = (char)('0' + v % 10);
        growpath[prefix_len + 3] = 0;
        oa_syscall(10, (long)growpath);
    }
    long growrm = oa_syscall(14, (long)"/ext2/MANY");
    oa_syscall3(1, 1, (long)msg_ext2_grow_done, sizeof(msg_ext2_grow_done) - 1);
    print_num(growrm);
    oa_syscall3(1, 1, (long)"\n", 1);

    long hfd = oa_syscall3(3, (long)"/ext2/HUGE.BIN", 2, 0);
    if (hfd >= 3) {
        unsigned long huge_off = 4UL * 1024UL * 1024UL + 123UL;
        char huge_buf[16];
        oa_syscall3(8, hfd, (long)huge_off, 0);
        long hn = oa_syscall3(4, hfd, (long)huge_buf, sizeof(huge_buf));
        if (hn > 0) {
            oa_syscall3(1, 1, (long)msg_ext2_huge, sizeof(msg_ext2_huge) - 1);
            oa_syscall3(1, 1, (long)huge_buf, hn);
            oa_syscall3(1, 1, (long)"\n", 1);
        }
        static const char huge_marker[] = "double-write";
        oa_syscall3(8, hfd, (long)huge_off, 0);
        oa_syscall3(1, hfd, (long)huge_marker, sizeof(huge_marker) - 1);
        oa_syscall3(8, hfd, (long)huge_off, 0);
        char huge_check[16];
        long hc = oa_syscall3(4, hfd, (long)huge_check, sizeof(huge_check));
        if (hc > 0) {
            oa_syscall3(1, 1, (long)msg_ext2_huge_write,
                        sizeof(msg_ext2_huge_write) - 1);
            oa_syscall3(1, 1, (long)huge_check, hc);
            oa_syscall3(1, 1, (long)"\n", 1);
        }
        oa_syscall3(8, hfd, (long)huge_off, 0);
        oa_syscall3(1, hfd, (long)huge_buf, (unsigned long)hn);
        oa_stat_t hst;
        if (oa_syscall3(12, (long)"/ext2/HUGE.BIN", (long)&hst, 0) == 0) {
            oa_syscall3(1, 1, (long)msg_ext2_huge_size,
                        sizeof(msg_ext2_huge_size) - 1);
            print_num((long)hst.size);
            oa_syscall3(1, 1, (long)"\n", 1);
        }
        oa_syscall(5, hfd);
    }

    static char large_wbuf[783];
    for (unsigned long i = 0; i < sizeof(large_wbuf); i++) {
        large_wbuf[i] = (char)('A' + (i % 26));
    }
    long lio = oa_syscall3(3, (long)"/tmp/large-io.bin", 2 | 64 | 512, 0);
    if (lio >= 3) {
        long lw = oa_syscall3(1, lio, (long)large_wbuf,
                              (long)sizeof(large_wbuf));
        oa_syscall3(8, lio, 0, 0);
        static char large_rbuf[1024];
        long lr = oa_syscall3(4, lio, (long)large_rbuf,
                              (long)sizeof(large_rbuf));
        int lok = lw == (long)sizeof(large_wbuf) &&
                  lr == (long)sizeof(large_wbuf);
        if (lok) {
            for (unsigned long i = 0; i < sizeof(large_wbuf); i++) {
                if (large_rbuf[i] != large_wbuf[i]) {
                    lok = 0;
                    break;
                }
            }
        }
        oa_syscall3(1, 1, (long)msg_large_io, sizeof(msg_large_io) - 1);
        print_num(lw);
        oa_syscall3(1, 1, (long)" ", 1);
        print_num(lr);
        oa_syscall3(1, 1, (long)" ", 1);
        print_num(lok);
        oa_syscall3(1, 1, (long)"\n", 1);
        oa_syscall(5, lio);
        oa_syscall(10, (long)"/tmp/large-io.bin");
    }

    long va = oa_mmap(4096);
    if (va > 0) {
        *(volatile unsigned long *)va = 0xA000UL + (unsigned long)pid;
    }

    unsigned long last = 0;
    for (int i = 0; i < 4; i++) {
        unsigned long tick;
        do {
            tick = (unsigned long)oa_syscall(6, 0);
        } while (tick == last);
        last = tick;
        oa_syscall(2, va);
    }

    oa_syscall3(1, 1, (long)msg_worker, sizeof(msg_worker) - 1);
    oa_syscall(60, 42);
    for (;;) {
    }
}
