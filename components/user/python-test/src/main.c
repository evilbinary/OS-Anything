/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Minimal embedded CPython 3.11.9 smoke test for EL0.
 */

#include "Python.h"
#include <stdio.h>

/* CPython's allocator and object arenas need far more than the default
 * 64 KiB freestanding musl heap.  Place a demand-paged arena in the EL0
 * extended data window via python.ld. */
static unsigned char g_python_heap[96UL * 1024UL * 1024UL]
    __attribute__((aligned(4096)));

unsigned char *oa_musl_heap_region(unsigned long *size) {
    if (size) {
        *size = (unsigned long)sizeof(g_python_heap);
    }
    return g_python_heap;
}

static void report_pyerr(const char *tag) {
    if (!PyErr_Occurred()) {
        return;
    }
    PyObject *type = NULL, *value = NULL, *tb = NULL;
    PyErr_Fetch(&type, &value, &tb);
    PyErr_NormalizeException(&type, &value, &tb);
    PyObject *text = value ? PyObject_Str(value) : NULL;
    const char *msg = text ? PyUnicode_AsUTF8(text) : NULL;
    const char *name = type ? ((PyTypeObject *)type)->tp_name : "?";
    printf("[python-test] %s error: %s: %s\n", tag, name, msg ? msg : "?");
    Py_XDECREF(text);
    Py_XDECREF(type);
    Py_XDECREF(value);
    Py_XDECREF(tb);
}

static int run_code(const char *label, const char *code) {
    PyObject *module = PyImport_AddModule("__main__");
    if (!module) {
        return -1;
    }
    PyObject *globals = PyModule_GetDict(module);
    PyObject *result = PyRun_String(code, Py_file_input, globals, globals);
    if (!result) {
        report_pyerr(label);
        return -1;
    }
    Py_DECREF(result);
    return 0;
}

int main(void) {
    printf("[python-test] start\n");

    PyConfig config;
    PyConfig_InitPythonConfig(&config);
    config.site_import = 0;
    config.write_bytecode = 0;
    config.install_signal_handlers = 0;
    config.use_hash_seed = 1;
    config.hash_seed = 0;

    PyStatus status = Py_InitializeFromConfig(&config);
    PyConfig_Clear(&config);
    if (PyStatus_Exception(status)) {
        printf("[python-test] init fail: %s\n",
               status.err_msg ? status.err_msg : "unknown");
        return 1;
    }
    printf("[python-test] init ok\n");

    const char *script =
        "values = [i * i for i in range(6)]\n"
        "total = sum(values)\n"
        "info = {'lang': 'python', 'version': '%d.%d' % __import__('sys').version_info[:2]}\n"
        "print('[python-test] exec', total, len(values), info['lang'], info['version'])\n"
        "__import__('sys').stdout.flush()\n";
    if (run_code("exec", script) != 0) {
        printf("[python-test] run fail\n");
        return 1;
    }
    printf("[python-test] run ok\n");

    int fin = Py_FinalizeEx();
    if (fin != 0) {
        printf("[python-test] finalize fail %d\n", fin);
        return 1;
    }
    printf("[python-test] ok\n");
    return 0;
}
