/*
 * Copyright (C) 2020-2026 Ramiro Polla
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

/*********************************************************************/
#include <filesystem>
#include <fstream>
#include <optional>
#include <vector>

#include <boost/log/trivial.hpp>
#include "PythonPrusaInterface.hpp"
#include "PythonScript.hpp"

/*********************************************************************/
#ifdef _WIN32
    #include "compat/w32dlfcn.h"
    #include "shlobj.h"
#else
    #include <dlfcn.h>
#endif

/*********************************************************************/
#ifdef _WIN32
static std::string wchar_to_utf8(wchar_t *w)
{
    int l = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(l - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), l, nullptr, nullptr);
    return s;
}
#endif

static void *dlopen_python(void)
{
    void *libpython_so = nullptr;
    char *path = getenv("PRUSASLICER_LIBPYTHON_PATH");
    if ( path != nullptr ) {
        BOOST_LOG_TRIVIAL(info) << "Trying to load libpython \"" << path << "\" (from PRUSASLICER_LIBPYTHON_PATH environment variable)...";
#if defined(_WIN32)
        libpython_so = LoadLibraryExA(path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
#else
        libpython_so = dlopen(path, RTLD_LAZY | RTLD_GLOBAL);
#endif
        BOOST_LOG_TRIVIAL(info) << ((libpython_so == nullptr) ? " not" : "") << " found";
    } else {
#if defined(_WIN32)
        static const char *paths[] = {
            "Python/Python315/python3.dll",
            "Python/Python314/python3.dll",
            "Python/Python313/python3.dll",
            "Python/Python312/python3.dll",
            "Python/Python311/python3.dll",
            "Python/Python310/python3.dll",
            "Python/Python39/python3.dll",
            "Python/Python38/python3.dll",
            "Python/Python37/python3.dll",
            "Python/Python36/python3.dll",
            "Python/Python35/python3.dll",
        };
        wchar_t *appdata;
        if ( SHGetKnownFolderPath(&FOLDERID_UserProgramFiles, KF_FLAG_DEFAULT, nullptr, &appdata) != 0 ) {
            BOOST_LOG_TRIVIAL(error) << "SHGetKnownFolderPath() failed";
            return nullptr;
        }
        std::string appdata_utf8 = wchar_to_utf8(appdata);
        CoTaskMemFree(appdata);
        for ( int i = 0; i < sizeof(paths) / sizeof(paths[0]) && (libpython_so == nullptr); i++ ) {
            std::string path = appdata_utf8 + "/" + paths[i];
            BOOST_LOG_TRIVIAL(info) << "Trying to load libpython \"" << path << "\" ...";
            libpython_so = LoadLibraryExA(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            BOOST_LOG_TRIVIAL(info) << ((libpython_so == nullptr) ? " not" : "") << " found";
        }
#else
        static const char *paths[] = {
#if defined(__APPLE__)
            "/Library/Frameworks/Python.framework/Versions/3.15/lib/libpython3.15.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.14/lib/libpython3.14.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.13/lib/libpython3.13.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.12/lib/libpython3.12.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.11/lib/libpython3.11.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.10/lib/libpython3.10.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.9/lib/libpython3.9.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.8/lib/libpython3.8.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.7/lib/libpython3.7.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.6/lib/libpython3.6.dylib",
            "/Library/Frameworks/Python.framework/Versions/3.5/lib/libpython3.5.dylib",
#else
            "libpython3.15m.so.1",
            "libpython3.15.so.1",
            "libpython3.14m.so.1",
            "libpython3.14.so.1",
            "libpython3.13m.so.1",
            "libpython3.13.so.1",
            "libpython3.12m.so.1",
            "libpython3.12.so.1",
            "libpython3.11m.so.1",
            "libpython3.11.so.1",
            "libpython3.10m.so.1",
            "libpython3.10.so.1",
            "libpython3.9m.so.1",
            "libpython3.9.so.1",
            "libpython3.8m.so.1",
            "libpython3.8.so.1",
            "libpython3.7m.so.1",
            "libpython3.7.so.1",
            "libpython3.6m.so.1",
            "libpython3.6.so.1",
            "libpython3.5m.so.1",
            "libpython3.5.so.1",
#endif
        };
        for ( size_t i = 0; i < sizeof(paths) / sizeof(paths[0]) && (libpython_so == nullptr); i++ ) {
            const char *path = paths[i];
            BOOST_LOG_TRIVIAL(info) << "Trying to load libpython \"" << path << "\" ...";
            libpython_so = dlopen(path, RTLD_LAZY | RTLD_GLOBAL);
            BOOST_LOG_TRIVIAL(info) << ((libpython_so == nullptr) ? " not" : "") << " found";
        }
#endif
    }
    return libpython_so;
}

/*********************************************************************/
static int dlsyms_python(PythonFunctions *pyfuncs, void *libpython_so)
{
    *(void **) &pyfuncs->PyBool_FromLong           = dlsym(libpython_so, "PyBool_FromLong");
    *(void **) &pyfuncs->PyBytes_AsStringAndSize   = dlsym(libpython_so, "PyBytes_AsStringAndSize");
    *(void **) &pyfuncs->PyBytes_FromStringAndSize = dlsym(libpython_so, "PyBytes_FromStringAndSize");
    *(void **) &pyfuncs->PyCFunction_NewEx         = dlsym(libpython_so, "PyCFunction_NewEx");
    *(void **) &pyfuncs->PyCallable_Check          = dlsym(libpython_so, "PyCallable_Check");
    *(void **) &pyfuncs->PyDict_GetItemString      = dlsym(libpython_so, "PyDict_GetItemString");
    *(void **) &pyfuncs->PyDict_New                = dlsym(libpython_so, "PyDict_New");
    *(void **) &pyfuncs->PyDict_Next               = dlsym(libpython_so, "PyDict_Next");
    *(void **) &pyfuncs->PyDict_SetItemString      = dlsym(libpython_so, "PyDict_SetItemString");
    *(void **) &pyfuncs->PyErr_Clear               = dlsym(libpython_so, "PyErr_Clear");
    *(void **) &pyfuncs->PyErr_Print               = dlsym(libpython_so, "PyErr_Print");
    *(void **) &pyfuncs->PyErr_SetString           = dlsym(libpython_so, "PyErr_SetString");
    *(void **) &pyfuncs->PyEval_GetBuiltins        = dlsym(libpython_so, "PyEval_GetBuiltins");
    *(void **) &pyfuncs->PyEval_RestoreThread      = dlsym(libpython_so, "PyEval_RestoreThread");
    *(void **) &pyfuncs->PyEval_SaveThread         = dlsym(libpython_so, "PyEval_SaveThread");
    *(void **) &pyfuncs->PyFloat_AsDouble          = dlsym(libpython_so, "PyFloat_AsDouble");
    *(void **) &pyfuncs->PyFloat_FromDouble        = dlsym(libpython_so, "PyFloat_FromDouble");
    *(void **) &pyfuncs->PyGILState_Ensure         = dlsym(libpython_so, "PyGILState_Ensure");
    *(void **) &pyfuncs->PyGILState_Release        = dlsym(libpython_so, "PyGILState_Release");
    *(void **) &pyfuncs->PyImport_ExecCodeModule   = dlsym(libpython_so, "PyImport_ExecCodeModule");
    *(void **) &pyfuncs->PyImport_ImportModule     = dlsym(libpython_so, "PyImport_ImportModule");
    *(void **) &pyfuncs->PyList_Append             = dlsym(libpython_so, "PyList_Append");
    *(void **) &pyfuncs->PyList_GetItem            = dlsym(libpython_so, "PyList_GetItem");
    *(void **) &pyfuncs->PyList_Insert             = dlsym(libpython_so, "PyList_Insert");
    *(void **) &pyfuncs->PyList_New                = dlsym(libpython_so, "PyList_New");
    *(void **) &pyfuncs->PyList_SetItem            = dlsym(libpython_so, "PyList_SetItem");
    *(void **) &pyfuncs->PyList_Size               = dlsym(libpython_so, "PyList_Size");
    *(void **) &pyfuncs->PyLong_AsLong             = dlsym(libpython_so, "PyLong_AsLong");
    *(void **) &pyfuncs->PyLong_AsLongLong         = dlsym(libpython_so, "PyLong_AsLongLong");
    *(void **) &pyfuncs->PyLong_AsSize_t           = dlsym(libpython_so, "PyLong_AsSize_t");
    *(void **) &pyfuncs->PyLong_FromLong           = dlsym(libpython_so, "PyLong_FromLong");
    *(void **) &pyfuncs->PyLong_FromLongLong       = dlsym(libpython_so, "PyLong_FromLongLong");
    *(void **) &pyfuncs->PyModule_GetDict          = dlsym(libpython_so, "PyModule_GetDict");
    *(void **) &pyfuncs->PyObject_CallFunction     = dlsym(libpython_so, "PyObject_CallFunction");
    *(void **) &pyfuncs->PyObject_GetAttrString    = dlsym(libpython_so, "PyObject_GetAttrString");
    *(void **) &pyfuncs->PyObject_Init             = dlsym(libpython_so, "PyObject_Init");
    *(void **) &pyfuncs->PyObject_Malloc           = dlsym(libpython_so, "PyObject_Malloc");
    *(void **) &pyfuncs->PyObject_Repr             = dlsym(libpython_so, "PyObject_Repr");
    *(void **) &pyfuncs->PyObject_Type             = dlsym(libpython_so, "PyObject_Type");
    *(void **) &pyfuncs->PyTuple_GetItem           = dlsym(libpython_so, "PyTuple_GetItem");
    *(void **) &pyfuncs->PyTuple_New               = dlsym(libpython_so, "PyTuple_New");
    *(void **) &pyfuncs->PyTuple_SetItem           = dlsym(libpython_so, "PyTuple_SetItem");
    *(void **) &pyfuncs->PyTuple_Size              = dlsym(libpython_so, "PyTuple_Size");
    *(void **) &pyfuncs->PyType_FromSpec           = dlsym(libpython_so, "PyType_FromSpec");
    *(void **) &pyfuncs->PyUnicode_AsUTF8AndSize   = dlsym(libpython_so, "PyUnicode_AsUTF8AndSize");
    *(void **) &pyfuncs->PyUnicode_FromString      = dlsym(libpython_so, "PyUnicode_FromString");
    *(void **) &pyfuncs->Py_CompileString          = dlsym(libpython_so, "Py_CompileString");
    *(void **) &pyfuncs->Py_DecRef                 = dlsym(libpython_so, "Py_DecRef");
    *(void **) &pyfuncs->Py_Finalize               = dlsym(libpython_so, "Py_Finalize");
    *(void **) &pyfuncs->Py_IncRef                 = dlsym(libpython_so, "Py_IncRef");
    *(void **) &pyfuncs->Py_Initialize             = dlsym(libpython_so, "Py_Initialize");
    return 1;
}

/*********************************************************************/
int ff_python_call_func_va(FFPythonContext *py_ctx, FFPythonObject **ppy_ret, FFPythonObject *py_func, va_list vl)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    std::vector<FFPythonObject *> argv;
    int ret = 0;
    while ( 42 ) {
        FFPythonObject *arg = va_arg(vl, FFPythonObject *);
        if ( arg == nullptr )
            break;
        argv.push_back(arg);
    }
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    PyObject *py_args = pyfuncs->PyTuple_New(argv.size());
    for ( size_t i = 0; i < argv.size(); i++ ) {
        pyfuncs->Py_IncRef(argv[i]);
        pyfuncs->PyTuple_SetItem(py_args, i, argv[i]);
    }
    PyObject *pyret = pyfuncs->PyObject_CallFunction((PyObject *) py_func, "O", py_args);
    pyfuncs->Py_DecRef(py_args);
    if ( pyret == nullptr ) {
        pyfuncs->PyErr_Print();
        ret = -1;
    } else {
        if ( ppy_ret != nullptr )
            *ppy_ret = (FFPythonObject *) pyret;
        else
            pyfuncs->Py_DecRef(pyret);
    }
    pyfuncs->PyGILState_Release(gstate);
    return ret;
}

/*********************************************************************/
static std::optional<std::string> script_read_file(const char *script_fname)
{
    std::ifstream f(std::filesystem::u8path(script_fname), std::ios::binary);
    if ( !f )
        return std::nullopt;
    std::string buf;
    f.seekg(0, std::ios::end);
    buf.resize(f.tellg());
    f.seekg(0);
    f.read(buf.data(), buf.size());
    return buf;
}

/*********************************************************************/
FFPythonContext *ff_python_init(const char *script_fname, const char *venv_path)
{
    FFPythonContext *py_ctx = new FFPythonContext();
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyObject *pysrc;
    PyObject *builtins;
    std::optional<std::string> buf;
    int ret = EINVAL;

    /* init context */
    py_ctx->script_fname = script_fname;

    py_ctx->libpython_so = dlopen_python();
    if ( py_ctx->libpython_so == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not find libpython in the usual places.";
        BOOST_LOG_TRIVIAL(error) << "Try specifying the path to libpython using the PRUSASLICER_LIBPYTHON_PATH environment variable.";
        goto end;
    }

    if ( !dlsyms_python(&py_ctx->pyfuncs, py_ctx->libpython_so) ) {
        BOOST_LOG_TRIVIAL(error) << "Could not load all necessary functions from libpython.";
        goto end;
    }

    /* load file */
    buf = script_read_file(script_fname);
    if ( !buf ) {
        BOOST_LOG_TRIVIAL(error) << "Could not open script file " << script_fname;
        goto end;
    }

    pyfuncs->Py_Initialize();

    if ( venv_path != nullptr && venv_path[0] != '\0' ) {
        std::filesystem::path lib = std::filesystem::path(venv_path) / "lib";
        bool found_dir = false;
        if ( !std::filesystem::is_directory(lib) ) {
            BOOST_LOG_TRIVIAL(warning) << "Could not find lib directory under venv " << venv_path;
        } else {
            for ( const auto &entry: std::filesystem::directory_iterator(lib) ) {
                if ( entry.path().filename().string().find("python") != 0 )
                    continue;
                std::filesystem::path sp = entry.path() / "site-packages";
                if ( !std::filesystem::is_directory(sp) )
                    continue;
                found_dir = true;
                BOOST_LOG_TRIVIAL(info) << "Adding venv site-packages to sys.path: " << sp.string();
                bool found = false;
                PyObject *sys_mod = nullptr;
                PyObject *sys_path = nullptr;
                PyObject *path_str = nullptr;
                sys_mod  = pyfuncs->PyImport_ImportModule("sys");
                if ( sys_mod == nullptr ) {
                    BOOST_LOG_TRIVIAL(error) << "Could not import sys";
                    goto venv_end;
                }
                sys_path = pyfuncs->PyObject_GetAttrString(sys_mod, "path");
                if ( sys_path == nullptr ) {
                    BOOST_LOG_TRIVIAL(error) << "Could not get sys.path";
                    goto venv_end;
                }
                path_str = pyfuncs->PyUnicode_FromString(sp.string().c_str());
                if ( pyfuncs->PyList_Insert(sys_path, 0, path_str) < 0 ) {
                    BOOST_LOG_TRIVIAL(error) << "Could not insert into sys.path";
                    goto venv_end;
                }
                found = true;
venv_end:
                if ( !found )
                    pyfuncs->PyErr_Print();
                if ( path_str != nullptr )
                    pyfuncs->Py_DecRef(path_str);
                if ( sys_path != nullptr )
                    pyfuncs->Py_DecRef(sys_path);
                if ( sys_mod != nullptr )
                    pyfuncs->Py_DecRef(sys_mod);
                break;
            }
            if ( !found_dir )
                BOOST_LOG_TRIVIAL(warning) << "Could not find python* directory under " << lib.string();
        }
    }

    {
        std::string script_dir = std::filesystem::path(script_fname).parent_path().string();
        BOOST_LOG_TRIVIAL(info) << "Adding script directory to sys.path: " << script_dir;
        PyObject *sys_mod  = pyfuncs->PyImport_ImportModule("sys");
        PyObject *sys_path = sys_mod  ? pyfuncs->PyObject_GetAttrString(sys_mod, "path") : nullptr;
        PyObject *path_str = sys_path ? pyfuncs->PyUnicode_FromString(script_dir.c_str())  : nullptr;
        if ( path_str == nullptr || pyfuncs->PyList_Insert(sys_path, 0, path_str) < 0 ) {
            BOOST_LOG_TRIVIAL(error) << "Could not add script directory to sys.path";
            pyfuncs->PyErr_Print();
        }
        if ( path_str != nullptr )
            pyfuncs->Py_DecRef(path_str);
        if ( sys_path != nullptr )
            pyfuncs->Py_DecRef(sys_path);
        if ( sys_mod != nullptr )
            pyfuncs->Py_DecRef(sys_mod);
    }

    pysrc = pyfuncs->Py_CompileString(buf->c_str(), script_fname, Py_file_input);
    if ( pysrc == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not compile script file " << script_fname;
        pyfuncs->PyErr_Print();
        goto end;
    }

    py_ctx->numpy = pyfuncs->PyImport_ImportModule("numpy");
    if ( py_ctx->numpy == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not import numpy";
        pyfuncs->PyErr_Print();
        goto end;
    }

    py_ctx->shapely = pyfuncs->PyImport_ImportModule("shapely");
    if ( py_ctx->shapely == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not import shapely";
        pyfuncs->PyErr_Print();
        goto end;
    }

    py_ctx->shapely_from_wkb = pyfuncs->PyObject_GetAttrString(py_ctx->shapely, "from_wkb");
    if ( py_ctx->shapely_from_wkb == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not get shapely.from_wkb";
        pyfuncs->PyErr_Print();
        goto end;
    }

    py_ctx->shapely_to_wkb = pyfuncs->PyObject_GetAttrString(py_ctx->shapely, "to_wkb");
    if ( py_ctx->shapely_to_wkb == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not get shapely.to_wkb";
        pyfuncs->PyErr_Print();
        goto end;
    }

    py_ctx->shapely_geometry = pyfuncs->PyImport_ImportModule("shapely.geometry");
    if ( py_ctx->shapely_geometry == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not import shapely.geometry";
        pyfuncs->PyErr_Print();
        goto end;
    }

    py_ctx->shapely_Polygon = pyfuncs->PyObject_GetAttrString(py_ctx->shapely_geometry, "Polygon");
    if ( py_ctx->shapely_Polygon == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not get shapely.geometry.Polygon";
        pyfuncs->PyErr_Print();
        goto end;
    }

    py_ctx->_module = pyfuncs->PyImport_ExecCodeModule("ffglitch", pysrc);
    if ( py_ctx->_module == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not eval script file " << script_fname;
        pyfuncs->PyErr_Print();
        goto end;
    }
    pyfuncs->Py_DecRef(pysrc);

    builtins = pyfuncs->PyEval_GetBuiltins();
    py_ctx->PyBool_Type      = pyfuncs->PyDict_GetItemString(builtins, "bool");
    py_ctx->PyDict_Type      = pyfuncs->PyDict_GetItemString(builtins, "dict");
    py_ctx->PyExc_IndexError = pyfuncs->PyDict_GetItemString(builtins, "IndexError");
    py_ctx->PyExc_TypeError  = pyfuncs->PyDict_GetItemString(builtins, "TypeError");
    py_ctx->PyList_Type      = pyfuncs->PyDict_GetItemString(builtins, "list");
    py_ctx->PyLong_Type      = pyfuncs->PyDict_GetItemString(builtins, "int");
    py_ctx->PyUnicode_Type   = pyfuncs->PyDict_GetItemString(builtins, "str");
    py_ctx->Py_None          = pyfuncs->PyDict_GetItemString(builtins, "None");
    py_ctx->Py_True          = pyfuncs->PyDict_GetItemString(builtins, "True");
    pyfuncs->Py_DecRef(builtins);

    py_ctx->PyNone_Type      = pyfuncs->PyObject_Type(py_ctx->Py_None);

    ff_python_create_prusaslicer_types(py_ctx);

    py_ctx->main_thread_state = pyfuncs->PyEval_SaveThread();

    ret = 0;

end:
    if ( ret != 0 ) {
        delete py_ctx;
        py_ctx = nullptr;
    }

    return py_ctx;
}

/*********************************************************************/
void ff_python_uninit(FFPythonContext **ppy_ctx)
{
    if (*ppy_ctx == nullptr)
        return;
    FFPythonContext *py_ctx = *ppy_ctx;
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;

    // Use PyGILState_Ensure rather than PyEval_RestoreThread(main_thread_state):
    // Print::~Print() may run on the GUI thread while Py_Initialize() and
    // PyEval_SaveThread() ran on the background slicing thread. Restoring a
    // thread state onto the wrong OS thread triggers "_PyThreadState_Attach:
    // non-NULL old thread state". PyGILState_Ensure is safe from any thread.
    //
    // We also skip Py_Finalize() and dlclose() for the same reason: both must
    // be called from the thread that called Py_Initialize(). C extension modules
    // (e.g. numpy) are not unloaded by Py_Finalize() anyway, and calling it
    // more than once per process breaks them. The OS cleans up on process exit.
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    pyfuncs->Py_DecRef(py_ctx->PS_SurfaceType);
    pyfuncs->Py_DecRef(py_ctx->PS_PrintConfigType);
    pyfuncs->Py_DecRef(py_ctx->PS_PrintObjectConfigType);
    pyfuncs->Py_DecRef(py_ctx->PS_PrintRegionConfigType);
    pyfuncs->Py_DecRef(py_ctx->PS_ParametersType);
    pyfuncs->Py_DecRef(py_ctx->PS_FlowType);
    pyfuncs->Py_DecRef(py_ctx->PyNone_Type);
    pyfuncs->Py_DecRef(py_ctx->shapely_Polygon);
    pyfuncs->Py_DecRef(py_ctx->shapely_geometry);
    pyfuncs->Py_DecRef(py_ctx->shapely_to_wkb);
    pyfuncs->Py_DecRef(py_ctx->shapely_from_wkb);
    pyfuncs->Py_DecRef(py_ctx->shapely);
    pyfuncs->Py_DecRef(py_ctx->_module);
    pyfuncs->Py_DecRef(py_ctx->numpy);
    pyfuncs->PyGILState_Release(gstate);

    delete py_ctx;
    *ppy_ctx = nullptr;
}

/*********************************************************************/
FFPythonObject *ff_python_get_func(FFPythonContext *py_ctx, const char *func_name, int required)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    PyObject *py_func = pyfuncs->PyObject_GetAttrString(py_ctx->_module, func_name);
    if ( py_func == nullptr
      || !pyfuncs->PyCallable_Check(py_func) )
    {
        if ( required ) {
            BOOST_LOG_TRIVIAL(error) << "Could not find function " << func_name << "() in " << py_ctx->script_fname;
            pyfuncs->PyErr_Print();
        }
        else {
            pyfuncs->PyErr_Clear();
        }
        if ( py_func != nullptr )
            pyfuncs->Py_DecRef(py_func);
        py_func = nullptr;
    }
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) py_func;
}

/*********************************************************************/
FFPythonObject *ff_python_get_method(FFPythonContext *py_ctx, FFPythonObject *obj, const char *method_name, int required)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    PyObject *py_method = pyfuncs->PyObject_GetAttrString((PyObject *) obj, method_name);
    if ( py_method == nullptr
      || !pyfuncs->PyCallable_Check(py_method) )
    {
        if ( required ) {
            BOOST_LOG_TRIVIAL(error) << "Could not find method " << method_name << "() in CFFSlicer";
            pyfuncs->PyErr_Print();
        } else {
            pyfuncs->PyErr_Clear();
        }
        if ( py_method != nullptr )
            pyfuncs->Py_DecRef(py_method);
        py_method = nullptr;
    }
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) py_method;
}

/*********************************************************************/
int ff_python_create_cff_slicer(FFPythonContext *py_ctx)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    int ret = 0;
    PyObject *cls = pyfuncs->PyObject_GetAttrString(py_ctx->_module, "CFFSlicer");
    if ( cls == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not find class CFFSlicer in " << py_ctx->script_fname;
        pyfuncs->PyErr_Print();
        ret = -1;
        goto end;
    }
    py_ctx->cff_slicer = pyfuncs->PyObject_CallFunction(cls, nullptr);
    pyfuncs->Py_DecRef(cls);
    if ( py_ctx->cff_slicer == nullptr ) {
        BOOST_LOG_TRIVIAL(error) << "Could not instantiate CFFSlicer";
        pyfuncs->PyErr_Print();
        ret = -1;
    }
end:
    pyfuncs->PyGILState_Release(gstate);
    return ret;
}

/*********************************************************************/
void ff_python_destroy_cff_slicer(FFPythonContext *py_ctx)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    pyfuncs->Py_DecRef(py_ctx->cff_slicer);
    py_ctx->cff_slicer = nullptr;
    pyfuncs->PyGILState_Release(gstate);
}

/*********************************************************************/
void ff_python_free_obj(FFPythonContext *py_ctx, FFPythonObject *py_obj)
{
    if ( py_obj != nullptr ) {
        PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
        PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
        pyfuncs->Py_DecRef((PyObject *) py_obj);
        pyfuncs->PyGILState_Release(gstate);
    }
}
