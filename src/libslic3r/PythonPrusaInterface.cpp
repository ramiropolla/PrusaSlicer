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
    const void *ptr;
} py_wrapper;

#define EPTR(val) ((void *)(intptr_t) val)

static PyObject *new_py_Flow(FFPythonContext *py_ctx, const Flow *flow);

/*********************************************************************/
enum FlowField {
    Flow_WIDTH,
    Flow_SCALED_WIDTH,
    Flow_HEIGHT,
    Flow_SPACING,
    Flow_SCALED_SPACING,
    Flow_NOZZLE_DIAMETER,
    Flow_BRIDGE,
    Flow_MM3_PER_MM,
};

static PyObject *py_Flow_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const Flow *flow = (const Flow *) s->ptr;
    switch ((FlowField)(intptr_t) closure) {
    case Flow_WIDTH:           return c->pyfuncs.PyFloat_FromDouble(flow->width());
    case Flow_SCALED_WIDTH:    return c->pyfuncs.PyLong_FromLong   (flow->scaled_width());
    case Flow_HEIGHT:          return c->pyfuncs.PyFloat_FromDouble(flow->height());
    case Flow_SPACING:         return c->pyfuncs.PyFloat_FromDouble(flow->spacing());
    case Flow_SCALED_SPACING:  return c->pyfuncs.PyLong_FromLong   (flow->scaled_spacing());
    case Flow_NOZZLE_DIAMETER: return c->pyfuncs.PyFloat_FromDouble(flow->nozzle_diameter());
    case Flow_BRIDGE:          return c->pyfuncs.PyBool_FromLong   (flow->bridge());
    case Flow_MM3_PER_MM:      return c->pyfuncs.PyFloat_FromDouble(flow->mm3_per_mm());
    }
    return nullptr;
}

static PyGetSetDef py_Flow_getset[] = {
    { "width",           py_Flow_get, nullptr, nullptr, EPTR(Flow_WIDTH) },
    { "scaled_width",    py_Flow_get, nullptr, nullptr, EPTR(Flow_SCALED_WIDTH) },
    { "height",          py_Flow_get, nullptr, nullptr, EPTR(Flow_HEIGHT) },
    { "spacing",         py_Flow_get, nullptr, nullptr, EPTR(Flow_SPACING) },
    { "scaled_spacing",  py_Flow_get, nullptr, nullptr, EPTR(Flow_SCALED_SPACING) },
    { "nozzle_diameter", py_Flow_get, nullptr, nullptr, EPTR(Flow_NOZZLE_DIAMETER) },
    { "bridge",          py_Flow_get, nullptr, nullptr, EPTR(Flow_BRIDGE) },
    { "mm3_per_mm",      py_Flow_get, nullptr, nullptr, EPTR(Flow_MM3_PER_MM) },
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
enum ParametersField {
    Parameters_CFF_INFILL_FLOW,
    Parameters_CFF_PERIMETER_FLOW,
    Parameters_EXT_MM3_PER_MM,
    Parameters_EXT_PERIMETER_FLOW,
    Parameters_LAYER_HEIGHT,
    Parameters_LAYER_ID,
    Parameters_MM3_PER_MM,
    Parameters_MM3_PER_MM_OVERHANG,
    Parameters_OVERHANG_FLOW,
    Parameters_PERIMETER_FLOW,
    Parameters_SCALED_RESOLUTION,
    Parameters_SOLID_INFILL_FLOW,
    Parameters_SPIRAL_VASE,
};

static PyObject *py_Parameters_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const PerimeterGenerator::Parameters *params = (const PerimeterGenerator::Parameters *) s->ptr;
    switch ((ParametersField)(intptr_t) closure) {
    case Parameters_CFF_INFILL_FLOW:     return new_py_Flow(c, &params->cff_infill_flow);
    case Parameters_CFF_PERIMETER_FLOW:  return new_py_Flow(c, &params->cff_perimeter_flow);
    case Parameters_EXT_MM3_PER_MM:      return c->pyfuncs.PyFloat_FromDouble(params->ext_mm3_per_mm);
    case Parameters_EXT_PERIMETER_FLOW:  return new_py_Flow(c, &params->ext_perimeter_flow);
    case Parameters_LAYER_HEIGHT:        return c->pyfuncs.PyFloat_FromDouble(params->layer_height);
    case Parameters_LAYER_ID:            return c->pyfuncs.PyLong_FromLong   (params->layer_id);
    case Parameters_MM3_PER_MM:          return c->pyfuncs.PyFloat_FromDouble(params->mm3_per_mm);
    case Parameters_MM3_PER_MM_OVERHANG: return c->pyfuncs.PyFloat_FromDouble(params->mm3_per_mm_overhang);
    case Parameters_OVERHANG_FLOW:       return new_py_Flow(c, &params->overhang_flow);
    case Parameters_PERIMETER_FLOW:      return new_py_Flow(c, &params->perimeter_flow);
    case Parameters_SCALED_RESOLUTION:   return c->pyfuncs.PyFloat_FromDouble(params->scaled_resolution);
    case Parameters_SOLID_INFILL_FLOW:   return new_py_Flow(c, &params->solid_infill_flow);
    case Parameters_SPIRAL_VASE:         return c->pyfuncs.PyBool_FromLong   (params->spiral_vase);
    }
    return nullptr;
}

static PyGetSetDef py_Parameters_getset[] = {
    { "cff_infill_flow",     py_Parameters_get, nullptr, nullptr, EPTR(Parameters_CFF_INFILL_FLOW) },
    { "cff_perimeter_flow",  py_Parameters_get, nullptr, nullptr, EPTR(Parameters_CFF_PERIMETER_FLOW) },
    { "ext_mm3_per_mm",      py_Parameters_get, nullptr, nullptr, EPTR(Parameters_EXT_MM3_PER_MM) },
    { "ext_perimeter_flow",  py_Parameters_get, nullptr, nullptr, EPTR(Parameters_EXT_PERIMETER_FLOW) },
    { "layer_height",        py_Parameters_get, nullptr, nullptr, EPTR(Parameters_LAYER_HEIGHT) },
    { "layer_id",            py_Parameters_get, nullptr, nullptr, EPTR(Parameters_LAYER_ID) },
    { "mm3_per_mm",          py_Parameters_get, nullptr, nullptr, EPTR(Parameters_MM3_PER_MM) },
    { "mm3_per_mm_overhang", py_Parameters_get, nullptr, nullptr, EPTR(Parameters_MM3_PER_MM_OVERHANG) },
    { "overhang_flow",       py_Parameters_get, nullptr, nullptr, EPTR(Parameters_OVERHANG_FLOW) },
    { "perimeter_flow",      py_Parameters_get, nullptr, nullptr, EPTR(Parameters_PERIMETER_FLOW) },
    { "scaled_resolution",   py_Parameters_get, nullptr, nullptr, EPTR(Parameters_SCALED_RESOLUTION) },
    { "solid_infill_flow",   py_Parameters_get, nullptr, nullptr, EPTR(Parameters_SOLID_INFILL_FLOW) },
    { "spiral_vase",         py_Parameters_get, nullptr, nullptr, EPTR(Parameters_SPIRAL_VASE) },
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
