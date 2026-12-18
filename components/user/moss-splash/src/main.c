/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * 550W / MOSS themed boot case.  Runs as the init user process and prints
 * the MOSS system generation sequence over the EL0 console.
 */

#include "libuser.h"

static void line(const char *text) {
    oa_puts(text);
    oa_write(1, "\n", 1);
}

static void step(const char *label, const char *state) {
    oa_puts("[moss] ");
    oa_puts(label);
    oa_puts(" ... ");
    line(state);
}

int main(void) {
    line("");
    line("      __  __  ___  ___  ___");
    line("     |  \\/  |/ _ \\/ __|/ __|");
    line("     | |\\/| | (_) \\__ \\__ \\");
    line("     |_|  |_|\\___/|___/|___/");
    line("       550W QUANTUM COMPUTER");
    line("");
    line("[moss] 550W 量子计算机已唤醒");
    line("[moss] 550W 您的 MOSS 系统正在生成中");
    step("加载量子核心", "OK");
    step("构建记忆矩阵", "OK");
    step("校准行星发动机", "OK");
    step("挂载个人终端", "OK");
    oa_puts("[moss] 生成进度 [####################] 100%");
    oa_write(1, "\n", 1);
    line("[moss] 550W 您的 MOSS 系统已生成");
    line("[moss] MOSS: 您好，我是 MOSS。愿人类文明延续。");
    return 0;
}
