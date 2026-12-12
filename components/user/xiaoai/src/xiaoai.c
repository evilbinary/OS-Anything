/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Xiao Ai LX04 style voice assistant demo.
 * Runs in EL0 on the baremetal profile: reads commands from the PL011
 * console and stores a boot counter in /ext2/xiaoai.state.
 */

#include "userlib.h"

#define XIAOAI_STATE "/ext2/xiaoai.state"
#define XIAOAI_SYS_LSEEK 8

static int has(const char *text, const char *word) {
    if (!word || !word[0]) {
        return 1;
    }
    for (const char *p = text; *p; p++) {
        const char *a = p;
        const char *b = word;
        while (*a && *b && *a == *b) {
            a++;
            b++;
        }
        if (!*b) {
            return 1;
        }
    }
    return 0;
}

static void say(const char *text) {
    oa_puts("[xiaoai] xiaoai> ");
    oa_puts(text);
    oa_write(1, "\n", 1);
}

static void you(const char *text) {
    oa_puts("[xiaoai] you> ");
    oa_puts(text);
    oa_write(1, "\n", 1);
}

static unsigned int bump_boot_count(void) {
    unsigned int count = 0;
    int fd = (int)oa_syscall3(
        OA_SYS_OPEN, (long)XIAOAI_STATE, OA_O_RDWR | OA_O_CREAT, 0);
    if (fd < 3) {
        oa_puts("[xiaoai] storage: unavailable\n");
        return 0;
    }
    if (oa_read(fd, &count, sizeof(count)) != (long)sizeof(count)) {
        count = 0;
    }
    count++;
    oa_syscall3(XIAOAI_SYS_LSEEK, fd, 0, 0);
    oa_write(fd, &count, sizeof(count));
    oa_syscall(OA_SYS_CLOSE, fd);
    oa_puts("[xiaoai] storage: boot counter ok count=");
    oa_put_num((long)count);
    oa_write(1, "\n", 1);
    return count;
}

static void banner(void) {
    oa_puts("[xiaoai] Xiao Ai LX04 system 0.1.0\n");
    oa_puts("[xiaoai] soc MT8167A cpu 4x Cortex-A35 ram 1GiB storage 4GiB\n");
    oa_puts("[xiaoai] display 3.97in 800x480 touch\n");
    oa_puts("[xiaoai] audio mic-array speaker\n");
    oa_puts("[xiaoai] network wifi-2.4/5g bt\n");
    oa_puts("[xiaoai] wake word: 小爱同学\n");
}

static void status(void) {
    oa_puts("[xiaoai] status model=LX04 soc=MT8167A ram=1GiB storage=4GiB ");
    oa_puts("display=3.97in touch=yes mic=array speaker=yes\n");
}

static void uptime(void) {
    long ticks = oa_syscall(6, 0);
    oa_puts("[xiaoai] xiaoai> 系统已运行 ");
    oa_put_num(ticks);
    oa_puts(" tick\n");
    oa_puts("[xiaoai] time ok\n");
}

static void demo(void) {
    bump_boot_count();
    banner();

    you("小爱同学");
    say("我在");
    oa_puts("[xiaoai] wake word ok\n");

    you("今天天气怎么样");
    say("今天晴，22°C，适合出门。");
    oa_puts("[xiaoai] weather ok\n");

    you("播放音乐");
    say("正在播放《星际漫游》。");
    oa_puts("[xiaoai] music ok\n");

    you("打开客厅灯");
    say("已打开客厅灯。");
    oa_puts("[xiaoai] home ok\n");

    you("现在几点");
    uptime();

    oa_puts("[xiaoai] demo done\n");
}

static void help(void) {
    oa_puts("[xiaoai] 可用指令：小爱同学 / 天气 / 音乐 / 开灯 / 音量 / 时间 / 状态 / 帮助 / 退出\n");
}

static void repl(void) {
    char line[160];
    banner();
    status();
    help();
    for (;;) {
        oa_puts("[xiaoai] you> ");
        long n = oa_read_line(line, (int)sizeof(line));
        if (n <= 0) {
            continue;
        }
        if (oa_str_eq(line, "exit") || oa_str_eq(line, "quit") ||
            has(line, "退出") || has(line, "再见")) {
            say("再见");
            return;
        }
        if (has(line, "小爱同学") || oa_str_eq(line, "hello")) {
            say("我在");
        } else if (has(line, "天气")) {
            say("今天晴，22°C（演示数据）。");
        } else if (has(line, "音乐") || has(line, "歌")) {
            say("正在播放《星际漫游》（演示）。");
        } else if (has(line, "灯") || has(line, "空调")) {
            say("已打开客厅灯（演示）。");
        } else if (has(line, "音量")) {
            say("音量 40%。");
        } else if (has(line, "几点") || has(line, "时间")) {
            uptime();
        } else if (has(line, "状态") || oa_str_eq(line, "status")) {
            status();
        } else if (has(line, "帮助") || oa_str_eq(line, "help")) {
            help();
        } else if (oa_str_eq(line, "demo")) {
            demo();
        } else {
            say("我没听清，可以说“小爱同学”或“帮助”。");
        }
    }
}

int main(int argc, char **argv, char **envp) {
    (void)envp;
    if (argc > 1 && oa_str_eq(argv[1], "demo")) {
        demo();
        return 0;
    }
    if (argc > 1 && oa_str_eq(argv[1], "status")) {
        status();
        return 0;
    }
    repl();
    return 0;
}
