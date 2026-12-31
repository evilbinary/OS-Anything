/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * musl syscall group: System V IPC (semaphores, message queues, shared
 * memory).  State is small, fixed-size user-mode emulation for EL0 images.
 */

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/syscall.h>
#include <fcntl.h>
#include <mqueue.h>
#include <signal.h>

#include "libc.h"
#include "libuser.h"
#include "musl_internal.h"

#define OA_IPC_CMD_MASK 0x100
#define OA_SEM_SETS 4
#define OA_SEM_MAX 8
#define OA_SEMVMX 32767
#define OA_SHM_MAX 4
#define OA_MSG_QMAX 4
#define OA_MSG_POOL 8
#define OA_MSG_TEXT 96
#define OA_MSG_QBASE 4096

typedef struct {
    int used;
    int key;
    unsigned int mode;
    unsigned short nsems;
    unsigned short pad;
    unsigned short val[OA_SEM_MAX];
    long long otime;
    long long ctime;
} oa_sem_set_t;

typedef struct {
    int used;
    int key;
    unsigned int mode;
    int rmid;
    unsigned long size;
    void *addr;
    int cpid;
    int lpid;
    unsigned long nattch;
    long long atime;
    long long dtime;
    long long ctime;
} oa_shm_t;

typedef struct {
    int used;
    int next;
    long long mtype;
    unsigned long len;
    unsigned char text[OA_MSG_TEXT];
} oa_msg_t;

typedef struct {
    int used;
    int key;
    unsigned int mode;
    unsigned long qbytes;
    long long cbytes;
    int head;
    int tail;
    int lspid;
    int lrpid;
    long long stime;
    long long rtime;
    long long ctime;
} oa_msgq_t;

static oa_sem_set_t g_sems[OA_SEM_SETS];
static oa_shm_t g_shms[OA_SHM_MAX];
static oa_msgq_t g_msgqs[OA_MSG_QMAX];
static oa_msg_t g_msgs[OA_MSG_POOL];

static long long musl_ipc_now(void) {
    long long ms = musl_clock_ms_for(CLOCK_REALTIME);
    return ms < 0 ? 0 : ms / 1000LL;
}

static void musl_ipc_sleep(void) {
    long rc = oa_sleep_ms(1);
    (void)rc;
}

static void musl_ipc_perm_fill(struct ipc_perm *perm, int key,
                               unsigned int mode, int seq) {
    memset(perm, 0, sizeof(*perm));
    perm->__key = key;
    perm->uid = 0;
    perm->gid = 0;
    perm->cuid = 0;
    perm->cgid = 0;
    perm->mode = mode;
    perm->__seq = seq;
}

static int musl_ipc_perm_ok(int key, int flg, int *exists) {
    *exists = 0;
    (void)key;
    if ((flg & IPC_CREAT) && (flg & IPC_EXCL)) {
        return 0;
    }
    return 1;
}

/* ---- SysV semaphores --------------------------------------------------- */

static long musl_semget(long a0, long a1, long a2) {
    int key = (int)a0;
    int nsems = (int)a1;
    int flg = (int)a2;
    if (nsems < 0 || nsems > OA_SEM_MAX) {
        return -EINVAL;
    }
    if (key != IPC_PRIVATE) {
        for (int i = 0; i < OA_SEM_SETS; i++) {
            if (g_sems[i].used && g_sems[i].key == key) {
                if ((flg & IPC_CREAT) && (flg & IPC_EXCL)) {
                    return -EEXIST;
                }
                return i;
            }
        }
        if (!(flg & IPC_CREAT)) {
            return -ENOENT;
        }
    }
    if (nsems <= 0) {
        return -EINVAL;
    }
    for (int i = 0; i < OA_SEM_SETS; i++) {
        if (g_sems[i].used) {
            continue;
        }
        memset(&g_sems[i], 0, sizeof(g_sems[i]));
        g_sems[i].used = 1;
        g_sems[i].key = key;
        g_sems[i].mode = (unsigned int)flg & 0777U;
        g_sems[i].nsems = (unsigned short)nsems;
        g_sems[i].ctime = musl_ipc_now();
        g_sems[i].otime = g_sems[i].ctime;
        return i;
    }
    return -ENOSPC;
}

static long musl_semctl(long a0, long a1, long a2, long a3) {
    int id = (int)a0;
    int num = (int)a1;
    int cmd = (int)a2 & ~OA_IPC_CMD_MASK;
    if (id < 0 || id >= OA_SEM_SETS || !g_sems[id].used) {
        return -EINVAL;
    }
    oa_sem_set_t *s = &g_sems[id];
    if (cmd == IPC_RMID) {
        memset(s, 0, sizeof(*s));
        return 0;
    }
    if (cmd == IPC_INFO || cmd == SEM_INFO) {
        if (a3) {
            struct seminfo *info = (struct seminfo *)(unsigned long)a3;
            memset(info, 0, sizeof(*info));
            info->semmni = OA_SEM_SETS;
            info->semmsl = OA_SEM_MAX;
            info->semmns = OA_SEM_SETS * OA_SEM_MAX;
            info->semvmx = OA_SEMVMX;
        }
        return 0;
    }
    if (cmd == IPC_SET) {
        if (!a3) {
            return -EFAULT;
        }
        const struct semid_ds *ds =
            (const struct semid_ds *)(unsigned long)a3;
        s->mode = (unsigned int)ds->sem_perm.mode & 0777U;
        s->ctime = musl_ipc_now();
        return 0;
    }
    if (cmd == IPC_STAT || cmd == SEM_STAT || cmd == SEM_STAT_ANY) {
        if (!a3) {
            return -EFAULT;
        }
        struct semid_ds *ds = (struct semid_ds *)(unsigned long)a3;
        memset(ds, 0, sizeof(*ds));
        musl_ipc_perm_fill(&ds->sem_perm, s->key, s->mode, id + 1);
        ds->sem_otime = (time_t)s->otime;
        ds->sem_ctime = (time_t)s->ctime;
        ds->sem_nsems = s->nsems;
        return 0;
    }
    if (num < 0 || num >= (int)s->nsems) {
        return -EINVAL;
    }
    switch (cmd) {
    case GETPID:
        return oa_getpid();
    case GETVAL:
        return s->val[num];
    case GETNCNT:
    case GETZCNT:
        return 0;
    case GETALL: {
        if (!a3) {
            return -EFAULT;
        }
        unsigned short *out = (unsigned short *)(unsigned long)a3;
        for (unsigned int i = 0; i < s->nsems; i++) {
            out[i] = s->val[i];
        }
        return 0;
    }
    case SETVAL: {
        int v = (int)a3;
        if (v < 0 || v > OA_SEMVMX) {
            return -ERANGE;
        }
        s->val[num] = (unsigned short)v;
        s->ctime = musl_ipc_now();
        return 0;
    }
    case SETALL: {
        if (!a3) {
            return -EFAULT;
        }
        const unsigned short *in =
            (const unsigned short *)(unsigned long)a3;
        for (unsigned int i = 0; i < s->nsems; i++) {
            if (in[i] > OA_SEMVMX) {
                return -ERANGE;
            }
        }
        for (unsigned int i = 0; i < s->nsems; i++) {
            s->val[i] = in[i];
        }
        s->ctime = musl_ipc_now();
        return 0;
    }
    default:
        return -EINVAL;
    }
}

static long musl_semop_do(long a0, long a1, long a2, const struct timespec *ts) {
    int id = (int)a0;
    const struct sembuf *ops = (const struct sembuf *)(unsigned long)a1;
    unsigned long nops = (unsigned long)a2;
    if (id < 0 || id >= OA_SEM_SETS || !g_sems[id].used) {
        return -EINVAL;
    }
    if (!ops || nops == 0 || nops > 1024) {
        return (nops == 0 && !ops) ? 0 : -EINVAL;
    }
    if (ts) {
        if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
            ts->tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
    }
    oa_sem_set_t *s = &g_sems[id];
    long long deadline = -1;
    if (ts) {
        long long now = musl_clock_ms_for(CLOCK_MONOTONIC);
        if (now < 0) {
            return (long)now;
        }
        deadline = now + (long long)ts->tv_sec * 1000LL +
                   (ts->tv_nsec + 999999L) / 1000000L;
    }
    for (;;) {
        unsigned short tmp[OA_SEM_MAX];
        for (int i = 0; i < OA_SEM_MAX; i++) {
            tmp[i] = 0;
        }
        for (unsigned int i = 0; i < s->nsems; i++) {
            tmp[i] = s->val[i];
        }
        int blocked = 0;
        int nowait = 0;
        for (unsigned long i = 0; i < nops; i++) {
            const struct sembuf *op = &ops[i];
            if (op->sem_flg & ~(IPC_NOWAIT | SEM_UNDO)) {
                return -EINVAL;
            }
            if (op->sem_num >= s->nsems) {
                return -EFBIG;
            }
            if (op->sem_op > 0) {
                unsigned int nv = (unsigned int)tmp[op->sem_num] +
                                  (unsigned int)op->sem_op;
                if (nv > OA_SEMVMX) {
                    return -ERANGE;
                }
                tmp[op->sem_num] = (unsigned short)nv;
            } else if (op->sem_op < 0) {
                unsigned int need = (unsigned int)(-(int)op->sem_op);
                if (tmp[op->sem_num] < need) {
                    blocked = 1;
                    if (op->sem_flg & IPC_NOWAIT) {
                        nowait = 1;
                    }
                    break;
                }
                tmp[op->sem_num] =
                    (unsigned short)(tmp[op->sem_num] - need);
            } else {
                if (tmp[op->sem_num] != 0) {
                    blocked = 1;
                    if (op->sem_flg & IPC_NOWAIT) {
                        nowait = 1;
                    }
                    break;
                }
            }
        }
        if (!blocked) {
            for (unsigned int i = 0; i < s->nsems; i++) {
                s->val[i] = tmp[i];
            }
            s->ctime = musl_ipc_now();
            return 0;
        }
        if (nowait) {
            return -EAGAIN;
        }
        if (deadline >= 0) {
            long long now = musl_clock_ms_for(CLOCK_MONOTONIC);
            if (now < 0) {
                return (long)now;
            }
            if (now >= deadline) {
                return -EAGAIN;
            }
        }
        musl_ipc_sleep();
    }
}

/* ---- SysV shared memory ------------------------------------------------ */

static long musl_shmget(long a0, long a1, long a2) {
    int key = (int)a0;
    unsigned long size = (unsigned long)a1;
    int flg = (int)a2;
    if (size > (unsigned long)PTRDIFF_MAX) {
        return -ENOMEM;
    }
    if (size > 4UL * 1024UL * 1024UL) {
        return -ENOMEM;
    }
    if (key != IPC_PRIVATE) {
        for (int i = 0; i < OA_SHM_MAX; i++) {
            if (g_shms[i].used && g_shms[i].key == key) {
                if ((flg & IPC_CREAT) && (flg & IPC_EXCL)) {
                    return -EEXIST;
                }
                if (size > g_shms[i].size) {
                    return -EINVAL;
                }
                return i;
            }
        }
        if (!(flg & IPC_CREAT)) {
            return -ENOENT;
        }
    }
    if (size == 0) {
        return -EINVAL;
    }
    long addr = oa_mmap_ex(0, size, OA_PROT_READ | OA_PROT_WRITE,
                           OA_MAP_SHARED | OA_MAP_ANONYMOUS, -1, 0);
    if (addr < 0) {
        return addr;
    }
    for (int i = 0; i < OA_SHM_MAX; i++) {
        if (g_shms[i].used) {
            continue;
        }
        memset(&g_shms[i], 0, sizeof(g_shms[i]));
        g_shms[i].used = 1;
        g_shms[i].key = key;
        g_shms[i].mode = (unsigned int)flg & 0777U;
        g_shms[i].size = size;
        g_shms[i].addr = (void *)(unsigned long)addr;
        g_shms[i].cpid = (int)oa_getpid();
        g_shms[i].ctime = musl_ipc_now();
        return i;
    }
    (void)oa_munmap_ex((void *)(unsigned long)addr, size);
    return -ENOSPC;
}

static long musl_shmat(long a0, long a1, long a2) {
    int id = (int)a0;
    (void)a1;
    (void)a2;
    if (id < 0 || id >= OA_SHM_MAX || !g_shms[id].used) {
        return -EINVAL;
    }
    oa_shm_t *s = &g_shms[id];
    if (s->rmid) {
        return -EIDRM;
    }
    s->nattch++;
    s->lpid = (int)oa_getpid();
    s->atime = musl_ipc_now();
    return (long)(unsigned long)s->addr;
}

static long musl_shmdt(long a0) {
    void *addr = (void *)(unsigned long)a0;
    if (!addr) {
        return -EINVAL;
    }
    for (int i = 0; i < OA_SHM_MAX; i++) {
        oa_shm_t *s = &g_shms[i];
        if (s->used && s->addr == addr) {
            if (s->nattch > 0) {
                s->nattch--;
            }
            s->dtime = musl_ipc_now();
            if (s->rmid && s->nattch == 0) {
                (void)oa_munmap_ex(s->addr, s->size);
                memset(s, 0, sizeof(*s));
            }
            return 0;
        }
    }
    return -EINVAL;
}

static long musl_shmctl(long a0, long a1, long a2) {
    int id = (int)a0;
    int cmd = (int)a1 & ~OA_IPC_CMD_MASK;
    if (id < 0 || id >= OA_SHM_MAX || !g_shms[id].used) {
        return -EINVAL;
    }
    oa_shm_t *s = &g_shms[id];
    if (cmd == IPC_RMID) {
        s->rmid = 1;
        if (s->nattch == 0) {
            (void)oa_munmap_ex(s->addr, s->size);
            memset(s, 0, sizeof(*s));
        }
        return 0;
    }
    if (cmd == IPC_SET) {
        if (!a2) {
            return -EFAULT;
        }
        const struct shmid_ds *ds =
            (const struct shmid_ds *)(unsigned long)a2;
        s->mode = (unsigned int)ds->shm_perm.mode & 0777U;
        s->ctime = musl_ipc_now();
        return 0;
    }
    if (cmd == IPC_STAT || cmd == SHM_STAT || cmd == SHM_STAT_ANY) {
        if (!a2) {
            return -EFAULT;
        }
        struct shmid_ds *ds = (struct shmid_ds *)(unsigned long)a2;
        memset(ds, 0, sizeof(*ds));
        musl_ipc_perm_fill(&ds->shm_perm, s->key, s->mode, id + 1);
        ds->shm_segsz = s->size;
        ds->shm_atime = (time_t)s->atime;
        ds->shm_dtime = (time_t)s->dtime;
        ds->shm_ctime = (time_t)s->ctime;
        ds->shm_cpid = (pid_t)s->cpid;
        ds->shm_lpid = (pid_t)s->lpid;
        ds->shm_nattch = s->nattch;
        return 0;
    }
    if (cmd == SHM_LOCK || cmd == SHM_UNLOCK) {
        return 0;
    }
    if (cmd == IPC_INFO) {
        if (a2) {
            struct shminfo *info = (struct shminfo *)(unsigned long)a2;
            memset(info, 0, sizeof(*info));
            info->shmmni = OA_SHM_MAX;
            info->shmmax = 4UL * 1024UL * 1024UL;
        }
        return 0;
    }
    return -EINVAL;
}

/* ---- SysV message queues ----------------------------------------------- */

static long musl_msgget(long a0, long a1) {
    int key = (int)a0;
    int flg = (int)a1;
    if (key != IPC_PRIVATE) {
        for (int i = 0; i < OA_MSG_QMAX; i++) {
            if (g_msgqs[i].used && g_msgqs[i].key == key) {
                if ((flg & IPC_CREAT) && (flg & IPC_EXCL)) {
                    return -EEXIST;
                }
                return i;
            }
        }
        if (!(flg & IPC_CREAT)) {
            return -ENOENT;
        }
    }
    for (int i = 0; i < OA_MSG_QMAX; i++) {
        if (g_msgqs[i].used) {
            continue;
        }
        memset(&g_msgqs[i], 0, sizeof(g_msgqs[i]));
        g_msgqs[i].used = 1;
        g_msgqs[i].key = key;
        g_msgqs[i].mode = (unsigned int)flg & 0777U;
        g_msgqs[i].qbytes = OA_MSG_QBASE;
        g_msgqs[i].head = -1;
        g_msgqs[i].tail = -1;
        g_msgqs[i].ctime = musl_ipc_now();
        return i;
    }
    return -ENOSPC;
}

static int musl_msg_alloc_slot(void) {
    for (int i = 0; i < OA_MSG_POOL; i++) {
        if (!g_msgs[i].used) {
            return i;
        }
    }
    return -1;
}

static long musl_msgsnd(long a0, long a1, long a2, long a3) {
    int id = (int)a0;
    const unsigned char *msg = (const unsigned char *)(unsigned long)a1;
    unsigned long len = (unsigned long)a2;
    int flg = (int)a3;
    if (id < 0 || id >= OA_MSG_QMAX || !g_msgqs[id].used) {
        return -EINVAL;
    }
    if (!msg || len > OA_MSG_TEXT ||
        (flg & ~(IPC_NOWAIT | 010000)) != 0) {
        return (len > OA_MSG_TEXT) ? -EINVAL : -EFAULT;
    }
    long long mtype = 0;
    memcpy(&mtype, msg, sizeof(mtype));
    if (mtype <= 0) {
        return -EINVAL;
    }
    oa_msgq_t *q = &g_msgqs[id];
    for (;;) {
        int slot = musl_msg_alloc_slot();
        if (slot >= 0 && q->cbytes + (long long)len <= (long long)q->qbytes) {
            oa_msg_t *m = &g_msgs[slot];
            memset(m, 0, sizeof(*m));
            m->used = 1;
            m->next = -1;
            m->mtype = mtype;
            m->len = len;
            if (len) {
                memcpy(m->text, msg + sizeof(long), len);
            }
            if (q->tail >= 0) {
                g_msgs[q->tail].next = slot;
                q->tail = slot;
            } else {
                q->head = slot;
                q->tail = slot;
            }
            q->cbytes += (long long)len;
            q->lspid = (int)oa_getpid();
            q->stime = musl_ipc_now();
            return 0;
        }
        if (flg & IPC_NOWAIT) {
            return -EAGAIN;
        }
        musl_ipc_sleep();
    }
}

static long musl_msgrcv(long a0, long a1, long a2, long a3, long a4) {
    int id = (int)a0;
    unsigned char *msg = (unsigned char *)(unsigned long)a1;
    unsigned long len = (unsigned long)a2;
    long mtype_req = (long)a3;
    int flg = (int)a4;
    if (id < 0 || id >= OA_MSG_QMAX || !g_msgqs[id].used) {
        return -EINVAL;
    }
    if (!msg || (flg & ~(IPC_NOWAIT | MSG_NOERROR | MSG_EXCEPT)) != 0) {
        return -EINVAL;
    }
    oa_msgq_t *q = &g_msgqs[id];
    for (;;) {
        int prev = -1;
        int cur = q->head;
        while (cur >= 0) {
            oa_msg_t *m = &g_msgs[cur];
            int match;
            if (mtype_req == 0) {
                match = 1;
            } else if (mtype_req > 0) {
                match = m->mtype == mtype_req;
            } else {
                match = m->mtype <= -mtype_req;
            }
            if (mtype_req < 0 && match) {
                int best = cur;
                int p = prev;
                int c = m->next;
                while (c >= 0) {
                    oa_msg_t *cm = &g_msgs[c];
                    if (cm->mtype <= -mtype_req &&
                        cm->mtype < g_msgs[best].mtype) {
                        best = c;
                        p = cur;
                    }
                    cur = c;
                    c = cm->next;
                }
                cur = best;
                prev = p;
                break;
            }
            if (match) {
                break;
            }
            prev = cur;
            cur = m->next;
        }
        if (cur < 0) {
            if (flg & IPC_NOWAIT) {
                return -ENOMSG;
            }
            musl_ipc_sleep();
            continue;
        }
        oa_msg_t *m = &g_msgs[cur];
        if (m->len > len) {
            if (!(flg & MSG_NOERROR)) {
                return -E2BIG;
            }
        }
        unsigned long copy = m->len < len ? m->len : len;
        memcpy(msg, &m->mtype, sizeof(long));
        if (copy) {
            memcpy(msg + sizeof(long), m->text, copy);
        }
        if (prev >= 0) {
            g_msgs[prev].next = m->next;
        } else {
            q->head = m->next;
        }
        if (q->tail == cur) {
            q->tail = prev;
        }
        q->cbytes -= (long long)m->len;
        if (q->cbytes < 0) {
            q->cbytes = 0;
        }
        q->lrpid = (int)oa_getpid();
        q->rtime = musl_ipc_now();
        memset(m, 0, sizeof(*m));
        return (long)copy;
    }
}

static long musl_msgctl(long a0, long a1, long a2) {
    int id = (int)a0;
    int cmd = (int)a1 & ~OA_IPC_CMD_MASK;
    if (id < 0 || id >= OA_MSG_QMAX || !g_msgqs[id].used) {
        return -EINVAL;
    }
    oa_msgq_t *q = &g_msgqs[id];
    if (cmd == IPC_RMID) {
        int cur = q->head;
        while (cur >= 0) {
            int next = g_msgs[cur].next;
            memset(&g_msgs[cur], 0, sizeof(g_msgs[cur]));
            cur = next;
        }
        memset(q, 0, sizeof(*q));
        return 0;
    }
    if (cmd == IPC_SET) {
        if (!a2) {
            return -EFAULT;
        }
        const struct msqid_ds *ds =
            (const struct msqid_ds *)(unsigned long)a2;
        q->mode = (unsigned int)ds->msg_perm.mode & 0777U;
        if (ds->msg_qbytes > 0) {
            q->qbytes = ds->msg_qbytes > OA_MSG_QBASE ? OA_MSG_QBASE
                                                      : ds->msg_qbytes;
        }
        q->ctime = musl_ipc_now();
        return 0;
    }
    if (cmd == IPC_STAT || cmd == MSG_STAT || cmd == MSG_STAT_ANY) {
        if (!a2) {
            return -EFAULT;
        }
        struct msqid_ds *ds = (struct msqid_ds *)(unsigned long)a2;
        memset(ds, 0, sizeof(*ds));
        musl_ipc_perm_fill(&ds->msg_perm, q->key, q->mode, id + 1);
        unsigned long qnum = 0;
        int cur = q->head;
        while (cur >= 0) {
            qnum++;
            cur = g_msgs[cur].next;
        }
        ds->msg_stime = (time_t)q->stime;
        ds->msg_rtime = (time_t)q->rtime;
        ds->msg_ctime = (time_t)q->ctime;
        ds->msg_cbytes = (unsigned long)q->cbytes;
        ds->msg_qnum = qnum;
        ds->msg_qbytes = q->qbytes;
        ds->msg_lspid = (pid_t)q->lspid;
        ds->msg_lrpid = (pid_t)q->lrpid;
        return 0;
    }
    if (cmd == IPC_INFO || cmd == MSG_INFO) {
        if (a2) {
            struct msginfo *info = (struct msginfo *)(unsigned long)a2;
            memset(info, 0, sizeof(*info));
            info->msgmni = OA_MSG_QMAX;
            info->msgmax = OA_MSG_TEXT;
            info->msgmnb = OA_MSG_QBASE;
        }
        return 0;
    }
    return -EINVAL;
}

static long musl_mq_open(long name, long flags, long mode, long attr) {
    if (!name) {
        return -EFAULT;
    }
    oa_mq_attr_t oa_attr;
    const oa_mq_attr_t *attrp = 0;
    if (attr) {
        const struct mq_attr *src = (const struct mq_attr *)(unsigned long)attr;
        oa_attr.mq_flags = src->mq_flags;
        oa_attr.mq_maxmsg = src->mq_maxmsg;
        oa_attr.mq_msgsize = src->mq_msgsize;
        oa_attr.mq_curmsgs = src->mq_curmsgs;
        for (int i = 0; i < 4; i++) {
            oa_attr.__unused[i] = 0;
        }
        attrp = &oa_attr;
    }
    return oa_mq_open((const char *)(unsigned long)name, (int)flags,
                      (int)mode, attrp);
}

static int musl_mq_timespec(long ptr, oa_timespec_t *out) {
    if (!ptr) {
        return 0;
    }
    const struct timespec *ts =
        (const struct timespec *)(unsigned long)ptr;
    out->tv_sec = (long long)ts->tv_sec;
    out->tv_nsec = (long long)ts->tv_nsec;
    return 1;
}

static long musl_mq_notify(long mqd, long sev) {
    if (!sev) {
        return oa_mq_notify((int)mqd, 0);
    }
    const struct sigevent *ev =
        (const struct sigevent *)(unsigned long)sev;
    oa_mq_notify_t n;
    n.notify = (int)ev->sigev_notify;
    n.signo = (int)ev->sigev_signo;
    n.tid = 0;
#ifdef SIGEV_THREAD_ID
    if (n.notify == SIGEV_THREAD_ID) {
        n.tid = (int)ev->sigev_notify_thread_id;
    }
#endif
    return oa_mq_notify((int)mqd, &n);
}

static long musl_mq_getsetattr(long mqd, long newattr, long oldattr) {
    oa_mq_attr_t na;
    oa_mq_attr_t oa;
    const oa_mq_attr_t *np = 0;
    oa_mq_attr_t *op = 0;
    if (newattr) {
        const struct mq_attr *src =
            (const struct mq_attr *)(unsigned long)newattr;
        na.mq_flags = src->mq_flags;
        na.mq_maxmsg = src->mq_maxmsg;
        na.mq_msgsize = src->mq_msgsize;
        na.mq_curmsgs = src->mq_curmsgs;
        np = &na;
    }
    if (oldattr) {
        op = &oa;
    }
    long rc = oa_mq_setattr((int)mqd, np, op);
    if (rc < 0) {
        return rc;
    }
    if (oldattr) {
        struct mq_attr *dst = (struct mq_attr *)(unsigned long)oldattr;
        dst->mq_flags = oa.mq_flags;
        dst->mq_maxmsg = oa.mq_maxmsg;
        dst->mq_msgsize = oa.mq_msgsize;
        dst->mq_curmsgs = oa.mq_curmsgs;
        for (int i = 0; i < 4; i++) {
            dst->__unused[i] = 0;
        }
    }
    return 0;
}

long musl_sys_ipc(long nr, long a0, long a1, long a2, long a3,
                  long a4, long a5) {
    switch (nr) {
    case SYS_mq_open:
        return musl_mq_open(a0, a1, a2, a3);
    case SYS_mq_unlink:
        return a0 ? oa_mq_unlink((const char *)(unsigned long)a0)
                  : -EFAULT;
    case SYS_mq_timedsend: {
        oa_timespec_t ts;
        const oa_timespec_t *tsp = musl_mq_timespec(a4, &ts) ? &ts : 0;
        return oa_mq_timedsend((int)a0,
                               (const void *)(unsigned long)a1,
                               (unsigned long)a2,
                               (unsigned int)a3, tsp);
    }
    case SYS_mq_timedreceive: {
        oa_timespec_t ts;
        const oa_timespec_t *tsp = musl_mq_timespec(a4, &ts) ? &ts : 0;
        return oa_mq_timedreceive((int)a0,
                                  (void *)(unsigned long)a1,
                                  (unsigned long)a2,
                                  (unsigned int *)(unsigned long)a3, tsp);
    }
    case SYS_mq_notify:
        return musl_mq_notify(a0, a1);
    case SYS_mq_getsetattr:
        return musl_mq_getsetattr(a0, a1, a2);
    case SYS_semget:
        return musl_semget(a0, a1, a2);
    case SYS_semctl:
        return musl_semctl(a0, a1, a2, a3);
    case SYS_semop:
        return musl_semop_do(a0, a1, a2, 0);
    case SYS_semtimedop:
        return musl_semop_do(a0, a1, a2,
                             (const struct timespec *)(unsigned long)a3);
    case SYS_shmget:
        return musl_shmget(a0, a1, a2);
    case SYS_shmat:
        return musl_shmat(a0, a1, a2);
    case SYS_shmdt:
        return musl_shmdt(a0);
    case SYS_shmctl:
        return musl_shmctl(a0, a1, a2);
    case SYS_msgget:
        return musl_msgget(a0, a1);
    case SYS_msgsnd:
        return musl_msgsnd(a0, a1, a2, a3);
    case SYS_msgrcv:
        return musl_msgrcv(a0, a1, a2, a3, a4);
    case SYS_msgctl:
        return musl_msgctl(a0, a1, a2);
    default:
        return OA_MUSL_SYSCALL_UNHANDLED;
    }
}
