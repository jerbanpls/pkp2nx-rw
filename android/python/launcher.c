// SPDX-License-Identifier: GPL-3.0-or-later
// The Python program for Android: python.org's release for it has only the library. It is packaged as
// lib/arm64-v8a/libpython_exec.so, because an app may start only programs that are named like libraries.
// Its standard library is in the app's own storage. PYTHONHOME says where, and is read here since
// Python itself ignores it under -I, which every tool is started with.
#include <Python.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    PyConfig config;
    PyConfig_InitPythonConfig(&config);
    PyStatus status = PyConfig_SetBytesArgv(&config, argc, argv);
    const char *home = getenv("PYTHONHOME");
    if (!PyStatus_Exception(status) && home)
        status = PyConfig_SetBytesString(&config, &config.home, home);
    if (!PyStatus_Exception(status))
        status = Py_InitializeFromConfig(&config);
    PyConfig_Clear(&config);
    if (PyStatus_Exception(status))
        Py_ExitStatusException(status);
    return Py_RunMain();
}
