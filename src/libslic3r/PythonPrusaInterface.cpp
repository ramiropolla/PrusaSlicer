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

#include "PerimeterGenerator.hpp"
#include "PythonPrusaInterface.hpp"
#include "PythonScript.hpp"

using namespace Slic3r;

/*********************************************************************/
typedef struct {
    PyObject ob_base;
    FFPythonContext *py_ctx;
    const Flow *flow;
} py_Flow;

static PyObject *py_Flow_get_bridge(PyObject *self, void *)
{
    py_Flow *s = (py_Flow *) self;
    return s->py_ctx->pyfuncs.PyBool_FromLong(s->flow->bridge());
}

static PyObject *py_Flow_get_height(PyObject *self, void *)
{
    py_Flow *s = (py_Flow *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->flow->height());
}

static PyObject *py_Flow_get_mm3_per_mm(PyObject *self, void *)
{
    py_Flow *s = (py_Flow *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->flow->mm3_per_mm());
}

static PyObject *py_Flow_get_nozzle_diameter(PyObject *self, void *)
{
    py_Flow *s = (py_Flow *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->flow->nozzle_diameter());
}

static PyObject *py_Flow_get_spacing(PyObject *self, void *)
{
    py_Flow *s = (py_Flow *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->flow->spacing());
}

static PyObject *py_Flow_get_width(PyObject *self, void *)
{
    py_Flow *s = (py_Flow *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->flow->width());
}

static PyGetSetDef py_Flow_getset[] = {
    { "bridge",          py_Flow_get_bridge,          nullptr, nullptr, nullptr },
    { "height",          py_Flow_get_height,          nullptr, nullptr, nullptr },
    { "mm3_per_mm",      py_Flow_get_mm3_per_mm,      nullptr, nullptr, nullptr },
    { "nozzle_diameter", py_Flow_get_nozzle_diameter, nullptr, nullptr, nullptr },
    { "spacing",         py_Flow_get_spacing,         nullptr, nullptr, nullptr },
    { "width",           py_Flow_get_width,           nullptr, nullptr, nullptr },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyType_Slot py_Flow_slots[] = {
    { Py_tp_getset, py_Flow_getset },
    { 0, nullptr },
};

static PyType_Spec py_Flow_spec = {
    "Flow",
    (int) sizeof(py_Flow),
    0,
    Py_TPFLAGS_DEFAULT,
    py_Flow_slots,
};

/*********************************************************************/
typedef struct {
    PyObject ob_base;
    FFPythonContext *py_ctx;
    const PerimeterGenerator::Parameters *params;
} py_Parameters;

static PyObject *new_py_Flow(FFPythonContext *py_ctx, const Flow *flow)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_Flow *obj = (py_Flow *) pyfuncs->PyObject_Malloc(sizeof(py_Flow));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_FlowType);
    obj->py_ctx = py_ctx;
    obj->flow = flow;
    return (PyObject *) obj;
}

static PyObject *py_Parameters_get_cff_infill_flow(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return new_py_Flow(s->py_ctx, &s->params->cff_infill_flow);
}

static PyObject *py_Parameters_get_cff_perimeter_flow(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return new_py_Flow(s->py_ctx, &s->params->cff_perimeter_flow);
}

static PyObject *py_Parameters_get_ext_mm3_per_mm(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->params->ext_mm3_per_mm);
}

static PyObject *py_Parameters_get_ext_perimeter_flow(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return new_py_Flow(s->py_ctx, &s->params->ext_perimeter_flow);
}

static PyObject *py_Parameters_get_layer_height(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->params->layer_height);
}

static PyObject *py_Parameters_get_layer_id(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return s->py_ctx->pyfuncs.PyLong_FromLong(s->params->layer_id);
}

static PyObject *py_Parameters_get_mm3_per_mm(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->params->mm3_per_mm);
}

static PyObject *py_Parameters_get_mm3_per_mm_overhang(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->params->mm3_per_mm_overhang);
}

static PyObject *py_Parameters_get_overhang_flow(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return new_py_Flow(s->py_ctx, &s->params->overhang_flow);
}

static PyObject *py_Parameters_get_perimeter_flow(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return new_py_Flow(s->py_ctx, &s->params->perimeter_flow);
}

static PyObject *py_Parameters_get_scaled_resolution(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return s->py_ctx->pyfuncs.PyFloat_FromDouble(s->params->scaled_resolution);
}

static PyObject *py_Parameters_get_solid_infill_flow(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return new_py_Flow(s->py_ctx, &s->params->solid_infill_flow);
}

static PyObject *py_Parameters_get_spiral_vase(PyObject *self, void *)
{
    py_Parameters *s = (py_Parameters *) self;
    return s->py_ctx->pyfuncs.PyBool_FromLong(s->params->spiral_vase);
}

static PyGetSetDef py_Parameters_getset[] = {
    { "cff_infill_flow",     py_Parameters_get_cff_infill_flow,     nullptr, nullptr, nullptr },
    { "cff_perimeter_flow",  py_Parameters_get_cff_perimeter_flow,  nullptr, nullptr, nullptr },
    { "ext_mm3_per_mm",      py_Parameters_get_ext_mm3_per_mm,      nullptr, nullptr, nullptr },
    { "ext_perimeter_flow",  py_Parameters_get_ext_perimeter_flow,  nullptr, nullptr, nullptr },
    { "layer_height",        py_Parameters_get_layer_height,        nullptr, nullptr, nullptr },
    { "layer_id",            py_Parameters_get_layer_id,            nullptr, nullptr, nullptr },
    { "mm3_per_mm",          py_Parameters_get_mm3_per_mm,          nullptr, nullptr, nullptr },
    { "mm3_per_mm_overhang", py_Parameters_get_mm3_per_mm_overhang, nullptr, nullptr, nullptr },
    { "overhang_flow",       py_Parameters_get_overhang_flow,       nullptr, nullptr, nullptr },
    { "perimeter_flow",      py_Parameters_get_perimeter_flow,      nullptr, nullptr, nullptr },
    { "scaled_resolution",   py_Parameters_get_scaled_resolution,   nullptr, nullptr, nullptr },
    { "solid_infill_flow",   py_Parameters_get_solid_infill_flow,   nullptr, nullptr, nullptr },
    { "spiral_vase",         py_Parameters_get_spiral_vase,         nullptr, nullptr, nullptr },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyType_Slot py_Parameters_slots[] = {
    { Py_tp_getset, py_Parameters_getset },
    { 0, nullptr },
};

static PyType_Spec py_Parameters_spec = {
    "Parameters",
    sizeof(py_Parameters),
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
    py_Parameters *obj = (py_Parameters *) pyfuncs->PyObject_Malloc(sizeof(py_Parameters));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_ParametersType);
    obj->py_ctx = py_ctx;
    obj->params = params;
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) obj;
}
