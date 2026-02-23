/*
 * Copyright (C) 2026 Ramiro Polla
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

#include <cstddef>
#include "PerimeterGenerator.hpp"
#include "PythonPrusaInterface.hpp"
#include "PythonScript.hpp"

using namespace Slic3r;

/*********************************************************************/
typedef struct {
    PyObject ob_base;
    FFPythonContext *py_ctx;
    const void *ptr;
} py_wrapper;

enum FieldType { FT_BOOL, FT_DOUBLE, FT_FLOAT, FT_FLOW, FT_INT };

typedef struct {
    FieldType type;
    size_t    offset;
} FieldDesc;

static PyObject *new_py_Flow(FFPythonContext *py_ctx, const Flow *flow);

static PyObject *py_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const FieldDesc *d = (const FieldDesc *) closure;
    const char *base = (const char *) s->ptr;
    switch (d->type) {
    case FT_BOOL:   return c->pyfuncs.PyBool_FromLong  (*(const bool   *)(base + d->offset));
    case FT_DOUBLE: return c->pyfuncs.PyFloat_FromDouble(*(const double *)(base + d->offset));
    case FT_FLOAT:  return c->pyfuncs.PyFloat_FromDouble(*(const float  *)(base + d->offset));
    case FT_FLOW:   return new_py_Flow(c,               (const Flow    *)(base + d->offset));
    case FT_INT:    return c->pyfuncs.PyLong_FromLong   (*(const int    *)(base + d->offset));
    }
    return nullptr;
}

/*********************************************************************/
namespace Slic3r {
struct PythonFlowAccessor {
    static constexpr size_t bridge          = offsetof(Flow, m_bridge);
    static constexpr size_t height          = offsetof(Flow, m_height);
    static constexpr size_t nozzle_diameter = offsetof(Flow, m_nozzle_diameter);
    static constexpr size_t spacing         = offsetof(Flow, m_spacing);
    static constexpr size_t width           = offsetof(Flow, m_width);
};
} // namespace Slic3r

static const FieldDesc flow_bridge          = { FT_BOOL,  Slic3r::PythonFlowAccessor::bridge };
static const FieldDesc flow_height          = { FT_FLOAT, Slic3r::PythonFlowAccessor::height };
static const FieldDesc flow_nozzle_diameter = { FT_FLOAT, Slic3r::PythonFlowAccessor::nozzle_diameter };
static const FieldDesc flow_spacing         = { FT_FLOAT, Slic3r::PythonFlowAccessor::spacing };
static const FieldDesc flow_width           = { FT_FLOAT, Slic3r::PythonFlowAccessor::width };

static PyGetSetDef py_Flow_getset[] = {
    { "bridge",          py_get, nullptr, nullptr, (void *) &flow_bridge },
    { "height",          py_get, nullptr, nullptr, (void *) &flow_height },
    { "nozzle_diameter", py_get, nullptr, nullptr, (void *) &flow_nozzle_diameter },
    { "spacing",         py_get, nullptr, nullptr, (void *) &flow_spacing },
    { "width",           py_get, nullptr, nullptr, (void *) &flow_width },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyType_Slot py_Flow_slots[] = {
    { Py_tp_getset, py_Flow_getset },
    { 0, nullptr },
};

static PyType_Spec py_Flow_spec = {
    "Flow",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_Flow_slots,
};

static PyObject *new_py_Flow(FFPythonContext *py_ctx, const Flow *flow)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_FlowType);
    obj->py_ctx = py_ctx;
    obj->ptr = flow;
    return (PyObject *) obj;
}

/*********************************************************************/
static const FieldDesc params_cff_infill_flow     = { FT_FLOW,   offsetof(PerimeterGenerator::Parameters, cff_infill_flow) };
static const FieldDesc params_cff_perimeter_flow  = { FT_FLOW,   offsetof(PerimeterGenerator::Parameters, cff_perimeter_flow) };
static const FieldDesc params_ext_mm3_per_mm      = { FT_DOUBLE, offsetof(PerimeterGenerator::Parameters, ext_mm3_per_mm) };
static const FieldDesc params_ext_perimeter_flow  = { FT_FLOW,   offsetof(PerimeterGenerator::Parameters, ext_perimeter_flow) };
static const FieldDesc params_layer_height        = { FT_DOUBLE, offsetof(PerimeterGenerator::Parameters, layer_height) };
static const FieldDesc params_layer_id            = { FT_INT,    offsetof(PerimeterGenerator::Parameters, layer_id) };
static const FieldDesc params_mm3_per_mm          = { FT_DOUBLE, offsetof(PerimeterGenerator::Parameters, mm3_per_mm) };
static const FieldDesc params_mm3_per_mm_overhang = { FT_DOUBLE, offsetof(PerimeterGenerator::Parameters, mm3_per_mm_overhang) };
static const FieldDesc params_overhang_flow       = { FT_FLOW,   offsetof(PerimeterGenerator::Parameters, overhang_flow) };
static const FieldDesc params_perimeter_flow      = { FT_FLOW,   offsetof(PerimeterGenerator::Parameters, perimeter_flow) };
static const FieldDesc params_scaled_resolution   = { FT_DOUBLE, offsetof(PerimeterGenerator::Parameters, scaled_resolution) };
static const FieldDesc params_solid_infill_flow   = { FT_FLOW,   offsetof(PerimeterGenerator::Parameters, solid_infill_flow) };
static const FieldDesc params_spiral_vase         = { FT_BOOL,   offsetof(PerimeterGenerator::Parameters, spiral_vase) };

static PyGetSetDef py_Parameters_getset[] = {
    { "cff_infill_flow",     py_get, nullptr, nullptr, (void *) &params_cff_infill_flow },
    { "cff_perimeter_flow",  py_get, nullptr, nullptr, (void *) &params_cff_perimeter_flow },
    { "ext_mm3_per_mm",      py_get, nullptr, nullptr, (void *) &params_ext_mm3_per_mm },
    { "ext_perimeter_flow",  py_get, nullptr, nullptr, (void *) &params_ext_perimeter_flow },
    { "layer_height",        py_get, nullptr, nullptr, (void *) &params_layer_height },
    { "layer_id",            py_get, nullptr, nullptr, (void *) &params_layer_id },
    { "mm3_per_mm",          py_get, nullptr, nullptr, (void *) &params_mm3_per_mm },
    { "mm3_per_mm_overhang", py_get, nullptr, nullptr, (void *) &params_mm3_per_mm_overhang },
    { "overhang_flow",       py_get, nullptr, nullptr, (void *) &params_overhang_flow },
    { "perimeter_flow",      py_get, nullptr, nullptr, (void *) &params_perimeter_flow },
    { "scaled_resolution",   py_get, nullptr, nullptr, (void *) &params_scaled_resolution },
    { "solid_infill_flow",   py_get, nullptr, nullptr, (void *) &params_solid_infill_flow },
    { "spiral_vase",         py_get, nullptr, nullptr, (void *) &params_spiral_vase },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyType_Slot py_Parameters_slots[] = {
    { Py_tp_getset, py_Parameters_getset },
    { 0, nullptr },
};

static PyType_Spec py_Parameters_spec = {
    "Parameters",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_Parameters_slots,
};

/*********************************************************************/
void ff_python_create_prusaslicer_types(FFPythonContext *py_ctx)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_ctx->PS_FlowType       = pyfuncs->PyType_FromSpec(&py_Flow_spec);
    py_ctx->PS_ParametersType = pyfuncs->PyType_FromSpec(&py_Parameters_spec);
}

/*********************************************************************/
FFPythonObject *ff_python_wrap_PerimeterGenerator_Parameters(FFPythonContext *py_ctx, const PerimeterGenerator::Parameters *params)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_ParametersType);
    obj->py_ctx = py_ctx;
    obj->ptr = params;
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) obj;
}
