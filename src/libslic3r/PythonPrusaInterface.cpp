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

#include <string>

#include "PerimeterGenerator.hpp"
#include "PythonPrusaInterface.hpp"
#include "PythonScript.hpp"

using namespace Slic3r;

/*********************************************************************/
typedef struct {
    PyObject ob_base;
    FFPythonContext *py_ctx;
    const void *ptr;
    const char *type_name;
    PyGetSetDef *getset;
} py_wrapper;

#define EPTR(val) ((void *)(intptr_t) val)

static PyObject *py_repr_from_getset(PyObject *self, PyGetSetDef *getset, const char *type_name)
{
    py_wrapper *_self = (py_wrapper *) self;
    PythonFunctions *pyfuncs = &_self->py_ctx->pyfuncs;
    std::string result = type_name;
    result += "(";
    bool first = true;
    for (PyGetSetDef *field = getset; field->name != nullptr; field++) {
        if (!first)
            result += ", ";
        first = false;
        result += field->name;
        result += "=";
        PyObject *val = field->get(self, field->closure);
        if (val != nullptr) {
            PyObject *repr = pyfuncs->PyObject_Repr(val);
            if (repr) {
                Py_ssize_t size;
                const char *s = pyfuncs->PyUnicode_AsUTF8AndSize(repr, &size);
                if (s)
                    result.append(s, size);
                pyfuncs->Py_DecRef(repr);
            }
            pyfuncs->Py_DecRef(val);
        }
    }
    result += ")";
    return pyfuncs->PyUnicode_FromString(result.c_str());
}

/*********************************************************************/
template <typename T, typename RT>
struct py_get_field {
    using getter_fn = RT (*)(T *self);
    const char *name;
    getter_fn func;

    static PyObject *convert_to_PyObject(PythonFunctions *pyfuncs, float val)
    {
        return pyfuncs->PyFloat_FromDouble(val);
    }
    static PyObject *convert_to_PyObject(PythonFunctions *pyfuncs, double val)
    {
        return pyfuncs->PyFloat_FromDouble(val);
    }
    static PyObject *convert_to_PyObject(PythonFunctions *pyfuncs, int val)
    {
        return pyfuncs->PyLong_FromLong(val);
    }
    static PyObject *convert_to_PyObject(PythonFunctions *pyfuncs, bool val)
    {
        return pyfuncs->PyBool_FromLong(val);
    }

    static PyObject *py_get_fn(PyObject *self, void *closure)
    {
        py_wrapper *_self = (py_wrapper *) self;
        FFPythonContext *py_ctx = _self->py_ctx;
        PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
        /* get val */
        getter_fn func = (getter_fn) closure;
        T *obj = (T *) _self->ptr;
        RT val = func(obj);
        /* convert to PyObject */
        return convert_to_PyObject(pyfuncs, val);
    }
};

template <typename T, std::size_t N>
struct py_getset {
    PyType_Slot m_slots[3] = {
        { Py_tp_getset, m_getset },
        { Py_tp_repr, (void *) py_repr },
    };
    PyType_Spec m_spec = {
        nullptr,
        (int) sizeof(py_wrapper),
        0,
        Py_TPFLAGS_DEFAULT,
        m_slots,
    };
    PyGetSetDef m_getset[N + 1];

    static PyObject *py_repr(PyObject *self)
    {
        py_wrapper *_self = (py_wrapper *) self;
        return py_repr_from_getset(self, _self->getset, _self->type_name);
    }

    template <typename RT>
    void add_field(size_t i, const py_get_field<T, RT> &field)
    {
        m_getset[i].name    = field.name;
        m_getset[i].get     = field.py_get_fn;
        m_getset[i].closure = (void *) field.func;
    }

    void parse(size_t i)
    {
        if (i != N) {
            // TODO print the correct size somewhere in the error
            fprintf(stderr, "Number of fields in %s should be %zu and not %zu.\n", m_spec.name, i, N);
            exit(-1);
        }
    }

    template <typename First, typename... Rest>
    void parse(size_t i, First first, Rest... rest)
    {
        add_field(i, first);
        parse(i + 1, rest...);
    }

    template <typename... Args>
    py_getset(const char *type_name, Args... fields)
    {
        m_spec.name = type_name;
        parse(0, fields...);
    }
};

/*********************************************************************/
static PyObject *new_py_Flow(FFPythonContext *py_ctx, const Flow *flow);
static PyObject *new_py_PrintRegionConfig(FFPythonContext *py_ctx, const PrintRegionConfig *config);
static PyObject *new_py_PrintObjectConfig(FFPythonContext *py_ctx, const PrintObjectConfig *config);
static PyObject *new_py_PrintConfig(FFPythonContext *py_ctx, const PrintConfig *config);
static PyObject *new_py_Polygon(FFPythonContext *py_ctx, const Polygon *polygon);
static PyObject *new_py_Polygons(FFPythonContext *py_ctx, const Polygons *polygons);
static PyObject *new_py_ExPolygon(FFPythonContext *py_ctx, const ExPolygon *expolygon);
static PyObject *new_py_ExPolygons(FFPythonContext *py_ctx, const ExPolygons *expolygons);

/*********************************************************************/
static py_getset<Flow, 9> py_Flow_getset = {
    "Flow",
    py_get_field<Flow, float>  { "width",                        [](auto *self) { return self->width(); } },
    py_get_field<Flow, int>    { "scaled_width",                 [](auto *self) { return self->scaled_width(); } },
    py_get_field<Flow, float>  { "height",                       [](auto *self) { return self->height(); } },
    py_get_field<Flow, float>  { "spacing",                      [](auto *self) { return self->spacing(); } },
    py_get_field<Flow, int>    { "scaled_spacing",               [](auto *self) { return self->scaled_spacing(); } },
    py_get_field<Flow, float>  { "nozzle_diameter",              [](auto *self) { return self->nozzle_diameter(); } },
    py_get_field<Flow, bool>   { "bridge",                       [](auto *self) { return self->bridge(); } },
    py_get_field<Flow, double> { "mm3_per_mm",                   [](auto *self) { return self->mm3_per_mm(); } },
    py_get_field<Flow, int>    { "scaled_elephant_foot_spacing", [](auto *self) { return self->scaled_elephant_foot_spacing(); } },
};

static PyObject *new_py_Flow(FFPythonContext *py_ctx, const Flow *flow)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_FlowType);
    obj->py_ctx = py_ctx;
    obj->ptr = flow;
    obj->type_name = py_Flow_getset.m_spec.name;
    obj->getset = py_Flow_getset.m_getset;
    return (PyObject *) obj;
}

/*********************************************************************/
enum PrintRegionConfigField {
    PrintRegionConfig_AUTOMATIC_INFILL_COMBINATION,
    PrintRegionConfig_AUTOMATIC_INFILL_COMBINATION_MAX_LAYER_HEIGHT,
    PrintRegionConfig_BRIDGE_ANGLE,
    PrintRegionConfig_BOTTOM_SOLID_LAYERS,
    PrintRegionConfig_BOTTOM_SOLID_MIN_THICKNESS,
    PrintRegionConfig_BRIDGE_FLOW_RATIO,
    PrintRegionConfig_BRIDGE_SPEED,
    PrintRegionConfig_ENSURE_VERTICAL_SHELL_THICKNESS,
    PrintRegionConfig_OVER_BRIDGE_SPEED,
    PrintRegionConfig_TOP_FILL_PATTERN,
    PrintRegionConfig_BOTTOM_FILL_PATTERN,
    PrintRegionConfig_EXTERNAL_PERIMETER_EXTRUSION_WIDTH,
    PrintRegionConfig_EXTERNAL_PERIMETER_SPEED,
    PrintRegionConfig_ENABLE_DYNAMIC_OVERHANG_SPEEDS,
    PrintRegionConfig_OVERHANG_SPEED_0,
    PrintRegionConfig_OVERHANG_SPEED_1,
    PrintRegionConfig_OVERHANG_SPEED_2,
    PrintRegionConfig_OVERHANG_SPEED_3,
    PrintRegionConfig_EXTERNAL_PERIMETERS_FIRST,
    PrintRegionConfig_EXTRA_PERIMETERS,
    PrintRegionConfig_EXTRA_PERIMETERS_ON_OVERHANGS,
    PrintRegionConfig_FILL_ANGLE,
    PrintRegionConfig_FILL_DENSITY,
    PrintRegionConfig_FILL_PATTERN,
    PrintRegionConfig_FUZZY_SKIN,
    PrintRegionConfig_FUZZY_SKIN_THICKNESS,
    PrintRegionConfig_FUZZY_SKIN_POINT_DIST,
    PrintRegionConfig_GAP_FILL_ENABLED,
    PrintRegionConfig_GAP_FILL_SPEED,
    PrintRegionConfig_INFILL_ANCHOR,
    PrintRegionConfig_INFILL_ANCHOR_MAX,
    PrintRegionConfig_INFILL_EXTRUDER,
    PrintRegionConfig_INFILL_EXTRUSION_WIDTH,
    PrintRegionConfig_INFILL_EVERY_LAYERS,
    PrintRegionConfig_INFILL_OVERLAP,
    PrintRegionConfig_INFILL_SPEED,
    PrintRegionConfig_IRONING,
    PrintRegionConfig_IRONING_TYPE,
    PrintRegionConfig_IRONING_FLOWRATE,
    PrintRegionConfig_IRONING_SPACING,
    PrintRegionConfig_IRONING_SPEED,
    PrintRegionConfig_OVERHANGS,
    PrintRegionConfig_PERIMETER_EXTRUDER,
    PrintRegionConfig_PERIMETER_EXTRUSION_WIDTH,
    PrintRegionConfig_PERIMETER_SPEED,
    PrintRegionConfig_PERIMETERS,
    PrintRegionConfig_SMALL_PERIMETER_SPEED,
    PrintRegionConfig_SOLID_INFILL_BELOW_AREA,
    PrintRegionConfig_SOLID_INFILL_EXTRUDER,
    PrintRegionConfig_SOLID_INFILL_EXTRUSION_WIDTH,
    PrintRegionConfig_SOLID_INFILL_EVERY_LAYERS,
    PrintRegionConfig_SOLID_INFILL_SPEED,
    PrintRegionConfig_THIN_WALLS,
    PrintRegionConfig_TOP_INFILL_EXTRUSION_WIDTH,
    PrintRegionConfig_TOP_SOLID_LAYERS,
    PrintRegionConfig_TOP_SOLID_MIN_THICKNESS,
    PrintRegionConfig_TOP_SOLID_INFILL_SPEED,
    PrintRegionConfig_WIPE_INTO_INFILL,
    PrintRegionConfig_TOP_ONE_PERIMETER_TYPE,
    PrintRegionConfig_ONLY_ONE_PERIMETER_FIRST_LAYER,
    PrintRegionConfig_SCARF_SEAM_PLACEMENT,
    PrintRegionConfig_SCARF_SEAM_ONLY_ON_SMOOTH,
    PrintRegionConfig_SCARF_SEAM_START_HEIGHT,
    PrintRegionConfig_SCARF_SEAM_ENTIRE_LOOP,
    PrintRegionConfig_SCARF_SEAM_LENGTH,
    PrintRegionConfig_SCARF_SEAM_MAX_SEGMENT_LENGTH,
    PrintRegionConfig_SCARF_SEAM_ON_INNER_PERIMETERS,
    PrintRegionConfig_CFF_EXTRUDER,
    PrintRegionConfig_CFF_DISABLE_RETRACTION,
    PrintRegionConfig_CFF_PERIMETERS,
    PrintRegionConfig_INNERMOST_PERIMETERS,
    PrintRegionConfig_CFF_PERIMETER_SPEED,
    PrintRegionConfig_CFF_PERIMETER_EXTRUSION_WIDTH,
    PrintRegionConfig_CFF_INFILL,
    PrintRegionConfig_CFF_INFILL_SPEED,
    PrintRegionConfig_CFF_INFILL_EXTRUSION_WIDTH,
};

static PyObject *py_PrintRegionConfig_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const PrintRegionConfig *cfg = (const PrintRegionConfig *) s->ptr;
    switch ((PrintRegionConfigField)(intptr_t) closure) {
    case PrintRegionConfig_AUTOMATIC_INFILL_COMBINATION:                  return c->pyfuncs.PyBool_FromLong   (cfg->automatic_infill_combination.value);
    case PrintRegionConfig_AUTOMATIC_INFILL_COMBINATION_MAX_LAYER_HEIGHT: return c->pyfuncs.PyFloat_FromDouble(cfg->automatic_infill_combination_max_layer_height.value);
    case PrintRegionConfig_BRIDGE_ANGLE:                                  return c->pyfuncs.PyFloat_FromDouble(cfg->bridge_angle.value);
    case PrintRegionConfig_BOTTOM_SOLID_LAYERS:                           return c->pyfuncs.PyLong_FromLong   (cfg->bottom_solid_layers.value);
    case PrintRegionConfig_BOTTOM_SOLID_MIN_THICKNESS:                    return c->pyfuncs.PyFloat_FromDouble(cfg->bottom_solid_min_thickness.value);
    case PrintRegionConfig_BRIDGE_FLOW_RATIO:                             return c->pyfuncs.PyFloat_FromDouble(cfg->bridge_flow_ratio.value);
    case PrintRegionConfig_BRIDGE_SPEED:                                  return c->pyfuncs.PyFloat_FromDouble(cfg->bridge_speed.value);
    case PrintRegionConfig_ENSURE_VERTICAL_SHELL_THICKNESS:               return c->pyfuncs.PyLong_FromLong   ((int) cfg->ensure_vertical_shell_thickness.value);
    case PrintRegionConfig_OVER_BRIDGE_SPEED:                             return c->pyfuncs.PyFloat_FromDouble(cfg->over_bridge_speed.value);
    case PrintRegionConfig_TOP_FILL_PATTERN:                              return c->pyfuncs.PyLong_FromLong   ((int) cfg->top_fill_pattern.value);
    case PrintRegionConfig_BOTTOM_FILL_PATTERN:                           return c->pyfuncs.PyLong_FromLong   ((int) cfg->bottom_fill_pattern.value);
    case PrintRegionConfig_EXTERNAL_PERIMETER_EXTRUSION_WIDTH:            return c->pyfuncs.PyFloat_FromDouble(cfg->external_perimeter_extrusion_width.value);
    case PrintRegionConfig_EXTERNAL_PERIMETER_SPEED:                      return c->pyfuncs.PyFloat_FromDouble(cfg->external_perimeter_speed.value);
    case PrintRegionConfig_ENABLE_DYNAMIC_OVERHANG_SPEEDS:                return c->pyfuncs.PyBool_FromLong   (cfg->enable_dynamic_overhang_speeds.value);
    case PrintRegionConfig_OVERHANG_SPEED_0:                              return c->pyfuncs.PyFloat_FromDouble(cfg->overhang_speed_0.value);
    case PrintRegionConfig_OVERHANG_SPEED_1:                              return c->pyfuncs.PyFloat_FromDouble(cfg->overhang_speed_1.value);
    case PrintRegionConfig_OVERHANG_SPEED_2:                              return c->pyfuncs.PyFloat_FromDouble(cfg->overhang_speed_2.value);
    case PrintRegionConfig_OVERHANG_SPEED_3:                              return c->pyfuncs.PyFloat_FromDouble(cfg->overhang_speed_3.value);
    case PrintRegionConfig_EXTERNAL_PERIMETERS_FIRST:                     return c->pyfuncs.PyBool_FromLong   (cfg->external_perimeters_first.value);
    case PrintRegionConfig_EXTRA_PERIMETERS:                              return c->pyfuncs.PyBool_FromLong   (cfg->extra_perimeters.value);
    case PrintRegionConfig_EXTRA_PERIMETERS_ON_OVERHANGS:                 return c->pyfuncs.PyBool_FromLong   (cfg->extra_perimeters_on_overhangs.value);
    case PrintRegionConfig_FILL_ANGLE:                                    return c->pyfuncs.PyFloat_FromDouble(cfg->fill_angle.value);
    case PrintRegionConfig_FILL_DENSITY:                                  return c->pyfuncs.PyFloat_FromDouble(cfg->fill_density.value);
    case PrintRegionConfig_FILL_PATTERN:                                  return c->pyfuncs.PyLong_FromLong   ((int) cfg->fill_pattern.value);
    case PrintRegionConfig_FUZZY_SKIN:                                    return c->pyfuncs.PyLong_FromLong   ((int) cfg->fuzzy_skin.value);
    case PrintRegionConfig_FUZZY_SKIN_THICKNESS:                          return c->pyfuncs.PyFloat_FromDouble(cfg->fuzzy_skin_thickness.value);
    case PrintRegionConfig_FUZZY_SKIN_POINT_DIST:                         return c->pyfuncs.PyFloat_FromDouble(cfg->fuzzy_skin_point_dist.value);
    case PrintRegionConfig_GAP_FILL_ENABLED:                              return c->pyfuncs.PyBool_FromLong   (cfg->gap_fill_enabled.value);
    case PrintRegionConfig_GAP_FILL_SPEED:                                return c->pyfuncs.PyFloat_FromDouble(cfg->gap_fill_speed.value);
    case PrintRegionConfig_INFILL_ANCHOR:                                 return c->pyfuncs.PyFloat_FromDouble(cfg->infill_anchor.value);
    case PrintRegionConfig_INFILL_ANCHOR_MAX:                             return c->pyfuncs.PyFloat_FromDouble(cfg->infill_anchor_max.value);
    case PrintRegionConfig_INFILL_EXTRUDER:                               return c->pyfuncs.PyLong_FromLong   (cfg->infill_extruder.value);
    case PrintRegionConfig_INFILL_EXTRUSION_WIDTH:                        return c->pyfuncs.PyFloat_FromDouble(cfg->infill_extrusion_width.value);
    case PrintRegionConfig_INFILL_EVERY_LAYERS:                           return c->pyfuncs.PyLong_FromLong   (cfg->infill_every_layers.value);
    case PrintRegionConfig_INFILL_OVERLAP:                                return c->pyfuncs.PyFloat_FromDouble(cfg->infill_overlap.value);
    case PrintRegionConfig_INFILL_SPEED:                                  return c->pyfuncs.PyFloat_FromDouble(cfg->infill_speed.value);
    case PrintRegionConfig_IRONING:                                       return c->pyfuncs.PyBool_FromLong   (cfg->ironing.value);
    case PrintRegionConfig_IRONING_TYPE:                                  return c->pyfuncs.PyLong_FromLong   ((int) cfg->ironing_type.value);
    case PrintRegionConfig_IRONING_FLOWRATE:                              return c->pyfuncs.PyFloat_FromDouble(cfg->ironing_flowrate.value);
    case PrintRegionConfig_IRONING_SPACING:                               return c->pyfuncs.PyFloat_FromDouble(cfg->ironing_spacing.value);
    case PrintRegionConfig_IRONING_SPEED:                                 return c->pyfuncs.PyFloat_FromDouble(cfg->ironing_speed.value);
    case PrintRegionConfig_OVERHANGS:                                     return c->pyfuncs.PyBool_FromLong   (cfg->overhangs.value);
    case PrintRegionConfig_PERIMETER_EXTRUDER:                            return c->pyfuncs.PyLong_FromLong   (cfg->perimeter_extruder.value);
    case PrintRegionConfig_PERIMETER_EXTRUSION_WIDTH:                     return c->pyfuncs.PyFloat_FromDouble(cfg->perimeter_extrusion_width.value);
    case PrintRegionConfig_PERIMETER_SPEED:                               return c->pyfuncs.PyFloat_FromDouble(cfg->perimeter_speed.value);
    case PrintRegionConfig_PERIMETERS:                                    return c->pyfuncs.PyLong_FromLong   (cfg->perimeters.value);
    case PrintRegionConfig_SMALL_PERIMETER_SPEED:                         return c->pyfuncs.PyFloat_FromDouble(cfg->small_perimeter_speed.value);
    case PrintRegionConfig_SOLID_INFILL_BELOW_AREA:                       return c->pyfuncs.PyFloat_FromDouble(cfg->solid_infill_below_area.value);
    case PrintRegionConfig_SOLID_INFILL_EXTRUDER:                         return c->pyfuncs.PyLong_FromLong   (cfg->solid_infill_extruder.value);
    case PrintRegionConfig_SOLID_INFILL_EXTRUSION_WIDTH:                  return c->pyfuncs.PyFloat_FromDouble(cfg->solid_infill_extrusion_width.value);
    case PrintRegionConfig_SOLID_INFILL_EVERY_LAYERS:                     return c->pyfuncs.PyLong_FromLong   (cfg->solid_infill_every_layers.value);
    case PrintRegionConfig_SOLID_INFILL_SPEED:                            return c->pyfuncs.PyFloat_FromDouble(cfg->solid_infill_speed.value);
    case PrintRegionConfig_THIN_WALLS:                                    return c->pyfuncs.PyBool_FromLong   (cfg->thin_walls.value);
    case PrintRegionConfig_TOP_INFILL_EXTRUSION_WIDTH:                    return c->pyfuncs.PyFloat_FromDouble(cfg->top_infill_extrusion_width.value);
    case PrintRegionConfig_TOP_SOLID_LAYERS:                              return c->pyfuncs.PyLong_FromLong   (cfg->top_solid_layers.value);
    case PrintRegionConfig_TOP_SOLID_MIN_THICKNESS:                       return c->pyfuncs.PyFloat_FromDouble(cfg->top_solid_min_thickness.value);
    case PrintRegionConfig_TOP_SOLID_INFILL_SPEED:                        return c->pyfuncs.PyFloat_FromDouble(cfg->top_solid_infill_speed.value);
    case PrintRegionConfig_WIPE_INTO_INFILL:                              return c->pyfuncs.PyBool_FromLong   (cfg->wipe_into_infill.value);
    case PrintRegionConfig_TOP_ONE_PERIMETER_TYPE:                        return c->pyfuncs.PyLong_FromLong   ((int) cfg->top_one_perimeter_type.value);
    case PrintRegionConfig_ONLY_ONE_PERIMETER_FIRST_LAYER:                return c->pyfuncs.PyBool_FromLong   (cfg->only_one_perimeter_first_layer.value);
    case PrintRegionConfig_SCARF_SEAM_PLACEMENT:                          return c->pyfuncs.PyLong_FromLong   ((int) cfg->scarf_seam_placement.value);
    case PrintRegionConfig_SCARF_SEAM_ONLY_ON_SMOOTH:                     return c->pyfuncs.PyBool_FromLong   (cfg->scarf_seam_only_on_smooth.value);
    case PrintRegionConfig_SCARF_SEAM_START_HEIGHT:                       return c->pyfuncs.PyFloat_FromDouble(cfg->scarf_seam_start_height.value);
    case PrintRegionConfig_SCARF_SEAM_ENTIRE_LOOP:                        return c->pyfuncs.PyBool_FromLong   (cfg->scarf_seam_entire_loop.value);
    case PrintRegionConfig_SCARF_SEAM_LENGTH:                             return c->pyfuncs.PyFloat_FromDouble(cfg->scarf_seam_length.value);
    case PrintRegionConfig_SCARF_SEAM_MAX_SEGMENT_LENGTH:                 return c->pyfuncs.PyFloat_FromDouble(cfg->scarf_seam_max_segment_length.value);
    case PrintRegionConfig_SCARF_SEAM_ON_INNER_PERIMETERS:                return c->pyfuncs.PyBool_FromLong   (cfg->scarf_seam_on_inner_perimeters.value);
    case PrintRegionConfig_CFF_EXTRUDER:                                  return c->pyfuncs.PyLong_FromLong   (cfg->cff_extruder.value);
    case PrintRegionConfig_CFF_DISABLE_RETRACTION:                        return c->pyfuncs.PyBool_FromLong   (cfg->cff_disable_retraction.value);
    case PrintRegionConfig_CFF_PERIMETERS:                                return c->pyfuncs.PyLong_FromLong   (cfg->cff_perimeters.value);
    case PrintRegionConfig_INNERMOST_PERIMETERS:                          return c->pyfuncs.PyLong_FromLong   (cfg->innermost_perimeters.value);
    case PrintRegionConfig_CFF_PERIMETER_SPEED:                           return c->pyfuncs.PyFloat_FromDouble(cfg->cff_perimeter_speed.value);
    case PrintRegionConfig_CFF_PERIMETER_EXTRUSION_WIDTH:                 return c->pyfuncs.PyFloat_FromDouble(cfg->cff_perimeter_extrusion_width.value);
    case PrintRegionConfig_CFF_INFILL:                                    return c->pyfuncs.PyBool_FromLong   (cfg->cff_infill.value);
    case PrintRegionConfig_CFF_INFILL_SPEED:                              return c->pyfuncs.PyFloat_FromDouble(cfg->cff_infill_speed.value);
    case PrintRegionConfig_CFF_INFILL_EXTRUSION_WIDTH:                    return c->pyfuncs.PyFloat_FromDouble(cfg->cff_infill_extrusion_width.value);
    }
    return nullptr;
}

static PyGetSetDef py_PrintRegionConfig_getset[] = {
    { "automatic_infill_combination",                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_AUTOMATIC_INFILL_COMBINATION) },
    { "automatic_infill_combination_max_layer_height", py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_AUTOMATIC_INFILL_COMBINATION_MAX_LAYER_HEIGHT) },
    { "bridge_angle",                                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_BRIDGE_ANGLE) },
    { "bottom_solid_layers",                           py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_BOTTOM_SOLID_LAYERS) },
    { "bottom_solid_min_thickness",                    py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_BOTTOM_SOLID_MIN_THICKNESS) },
    { "bridge_flow_ratio",                             py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_BRIDGE_FLOW_RATIO) },
    { "bridge_speed",                                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_BRIDGE_SPEED) },
    { "ensure_vertical_shell_thickness",               py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_ENSURE_VERTICAL_SHELL_THICKNESS) },
    { "over_bridge_speed",                             py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_OVER_BRIDGE_SPEED) },
    { "top_fill_pattern",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_TOP_FILL_PATTERN) },
    { "bottom_fill_pattern",                           py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_BOTTOM_FILL_PATTERN) },
    { "external_perimeter_extrusion_width",            py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_EXTERNAL_PERIMETER_EXTRUSION_WIDTH) },
    { "external_perimeter_speed",                      py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_EXTERNAL_PERIMETER_SPEED) },
    { "enable_dynamic_overhang_speeds",                py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_ENABLE_DYNAMIC_OVERHANG_SPEEDS) },
    { "overhang_speed_0",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_OVERHANG_SPEED_0) },
    { "overhang_speed_1",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_OVERHANG_SPEED_1) },
    { "overhang_speed_2",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_OVERHANG_SPEED_2) },
    { "overhang_speed_3",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_OVERHANG_SPEED_3) },
    { "external_perimeters_first",                     py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_EXTERNAL_PERIMETERS_FIRST) },
    { "extra_perimeters",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_EXTRA_PERIMETERS) },
    { "extra_perimeters_on_overhangs",                 py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_EXTRA_PERIMETERS_ON_OVERHANGS) },
    { "fill_angle",                                    py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_FILL_ANGLE) },
    { "fill_density",                                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_FILL_DENSITY) },
    { "fill_pattern",                                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_FILL_PATTERN) },
    { "fuzzy_skin",                                    py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_FUZZY_SKIN) },
    { "fuzzy_skin_thickness",                          py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_FUZZY_SKIN_THICKNESS) },
    { "fuzzy_skin_point_dist",                         py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_FUZZY_SKIN_POINT_DIST) },
    { "gap_fill_enabled",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_GAP_FILL_ENABLED) },
    { "gap_fill_speed",                                py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_GAP_FILL_SPEED) },
    { "infill_anchor",                                 py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_INFILL_ANCHOR) },
    { "infill_anchor_max",                             py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_INFILL_ANCHOR_MAX) },
    { "infill_extruder",                               py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_INFILL_EXTRUDER) },
    { "infill_extrusion_width",                        py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_INFILL_EXTRUSION_WIDTH) },
    { "infill_every_layers",                           py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_INFILL_EVERY_LAYERS) },
    { "infill_overlap",                                py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_INFILL_OVERLAP) },
    { "infill_speed",                                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_INFILL_SPEED) },
    { "ironing",                                       py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_IRONING) },
    { "ironing_type",                                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_IRONING_TYPE) },
    { "ironing_flowrate",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_IRONING_FLOWRATE) },
    { "ironing_spacing",                               py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_IRONING_SPACING) },
    { "ironing_speed",                                 py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_IRONING_SPEED) },
    { "overhangs",                                     py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_OVERHANGS) },
    { "perimeter_extruder",                            py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_PERIMETER_EXTRUDER) },
    { "perimeter_extrusion_width",                     py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_PERIMETER_EXTRUSION_WIDTH) },
    { "perimeter_speed",                               py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_PERIMETER_SPEED) },
    { "perimeters",                                    py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_PERIMETERS) },
    { "small_perimeter_speed",                         py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SMALL_PERIMETER_SPEED) },
    { "solid_infill_below_area",                       py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SOLID_INFILL_BELOW_AREA) },
    { "solid_infill_extruder",                         py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SOLID_INFILL_EXTRUDER) },
    { "solid_infill_extrusion_width",                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SOLID_INFILL_EXTRUSION_WIDTH) },
    { "solid_infill_every_layers",                     py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SOLID_INFILL_EVERY_LAYERS) },
    { "solid_infill_speed",                            py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SOLID_INFILL_SPEED) },
    { "thin_walls",                                    py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_THIN_WALLS) },
    { "top_infill_extrusion_width",                    py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_TOP_INFILL_EXTRUSION_WIDTH) },
    { "top_solid_layers",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_TOP_SOLID_LAYERS) },
    { "top_solid_min_thickness",                       py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_TOP_SOLID_MIN_THICKNESS) },
    { "top_solid_infill_speed",                        py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_TOP_SOLID_INFILL_SPEED) },
    { "wipe_into_infill",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_WIPE_INTO_INFILL) },
    { "top_one_perimeter_type",                        py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_TOP_ONE_PERIMETER_TYPE) },
    { "only_one_perimeter_first_layer",                py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_ONLY_ONE_PERIMETER_FIRST_LAYER) },
    { "scarf_seam_placement",                          py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SCARF_SEAM_PLACEMENT) },
    { "scarf_seam_only_on_smooth",                     py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SCARF_SEAM_ONLY_ON_SMOOTH) },
    { "scarf_seam_start_height",                       py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SCARF_SEAM_START_HEIGHT) },
    { "scarf_seam_entire_loop",                        py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SCARF_SEAM_ENTIRE_LOOP) },
    { "scarf_seam_length",                             py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SCARF_SEAM_LENGTH) },
    { "scarf_seam_max_segment_length",                 py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SCARF_SEAM_MAX_SEGMENT_LENGTH) },
    { "scarf_seam_on_inner_perimeters",                py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_SCARF_SEAM_ON_INNER_PERIMETERS) },
    { "cff_extruder",                                  py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_CFF_EXTRUDER) },
    { "cff_disable_retraction",                        py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_CFF_DISABLE_RETRACTION) },
    { "cff_perimeters",                                py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_CFF_PERIMETERS) },
    { "innermost_perimeters",                          py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_INNERMOST_PERIMETERS) },
    { "cff_perimeter_speed",                           py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_CFF_PERIMETER_SPEED) },
    { "cff_perimeter_extrusion_width",                 py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_CFF_PERIMETER_EXTRUSION_WIDTH) },
    { "cff_infill",                                    py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_CFF_INFILL) },
    { "cff_infill_speed",                              py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_CFF_INFILL_SPEED) },
    { "cff_infill_extrusion_width",                    py_PrintRegionConfig_get, nullptr, nullptr, EPTR(PrintRegionConfig_CFF_INFILL_EXTRUSION_WIDTH) },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyObject *py_PrintRegionConfig_repr(PyObject *self)
{
    return py_repr_from_getset(self, py_PrintRegionConfig_getset, "PrintRegionConfig");
}

static PyType_Slot py_PrintRegionConfig_slots[] = {
    { Py_tp_getset, py_PrintRegionConfig_getset },
    { Py_tp_repr,   (void *) py_PrintRegionConfig_repr },
    { 0, nullptr },
};

static PyType_Spec py_PrintRegionConfig_spec = {
    "PrintRegionConfig",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_PrintRegionConfig_slots,
};

static PyObject *new_py_PrintRegionConfig(FFPythonContext *py_ctx, const PrintRegionConfig *config)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_PrintRegionConfigType);
    obj->py_ctx = py_ctx;
    obj->ptr = config;
    return (PyObject *) obj;
}

/*********************************************************************/
enum PrintObjectConfigField {
    PrintObjectConfig_BRIM_SEPARATION,
    PrintObjectConfig_BRIM_TYPE,
    PrintObjectConfig_BRIM_WIDTH,
    PrintObjectConfig_DONT_SUPPORT_BRIDGES,
    PrintObjectConfig_ELEFANT_FOOT_COMPENSATION,
    PrintObjectConfig_EXTRUSION_WIDTH,
    PrintObjectConfig_FIRST_LAYER_ACCELERATION_OVER_RAFT,
    PrintObjectConfig_FIRST_LAYER_SPEED_OVER_RAFT,
    PrintObjectConfig_INTERFACE_SHELLS,
    PrintObjectConfig_LAYER_HEIGHT,
    PrintObjectConfig_MMU_SEGMENTED_REGION_MAX_WIDTH,
    PrintObjectConfig_MMU_SEGMENTED_REGION_INTERLOCKING_DEPTH,
    PrintObjectConfig_RAFT_CONTACT_DISTANCE,
    PrintObjectConfig_RAFT_EXPANSION,
    PrintObjectConfig_RAFT_FIRST_LAYER_DENSITY,
    PrintObjectConfig_RAFT_FIRST_LAYER_EXPANSION,
    PrintObjectConfig_RAFT_LAYERS,
    PrintObjectConfig_SEAM_POSITION,
    PrintObjectConfig_STAGGERED_INNER_SEAMS,
    PrintObjectConfig_SLICE_CLOSING_RADIUS,
    PrintObjectConfig_SLICING_MODE,
    PrintObjectConfig_PERIMETER_GENERATOR,
    PrintObjectConfig_WALL_TRANSITION_LENGTH,
    PrintObjectConfig_WALL_TRANSITION_FILTER_DEVIATION,
    PrintObjectConfig_WALL_TRANSITION_ANGLE,
    PrintObjectConfig_WALL_DISTRIBUTION_COUNT,
    PrintObjectConfig_MIN_FEATURE_SIZE,
    PrintObjectConfig_MIN_BEAD_WIDTH,
    PrintObjectConfig_SUPPORT_MATERIAL,
    PrintObjectConfig_SUPPORT_MATERIAL_AUTO,
    PrintObjectConfig_SUPPORT_MATERIAL_ANGLE,
    PrintObjectConfig_SUPPORT_MATERIAL_BUILDPLATE_ONLY,
    PrintObjectConfig_SUPPORT_MATERIAL_CONTACT_DISTANCE,
    PrintObjectConfig_SUPPORT_MATERIAL_BOTTOM_CONTACT_DISTANCE,
    PrintObjectConfig_SUPPORT_MATERIAL_ENFORCE_LAYERS,
    PrintObjectConfig_SUPPORT_MATERIAL_EXTRUDER,
    PrintObjectConfig_SUPPORT_MATERIAL_EXTRUSION_WIDTH,
    PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_CONTACT_LOOPS,
    PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_EXTRUDER,
    PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_LAYERS,
    PrintObjectConfig_SUPPORT_MATERIAL_BOTTOM_INTERFACE_LAYERS,
    PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_SPACING,
    PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_SPEED,
    PrintObjectConfig_SUPPORT_MATERIAL_PATTERN,
    PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_PATTERN,
    PrintObjectConfig_SUPPORT_MATERIAL_CLOSING_RADIUS,
    PrintObjectConfig_SUPPORT_MATERIAL_SPACING,
    PrintObjectConfig_SUPPORT_MATERIAL_SPEED,
    PrintObjectConfig_SUPPORT_MATERIAL_STYLE,
    PrintObjectConfig_SUPPORT_MATERIAL_SYNCHRONIZE_LAYERS,
    PrintObjectConfig_SUPPORT_MATERIAL_THRESHOLD,
    PrintObjectConfig_SUPPORT_MATERIAL_WITH_SHEATH,
    PrintObjectConfig_SUPPORT_MATERIAL_XY_SPACING,
    PrintObjectConfig_SUPPORT_TREE_ANGLE,
    PrintObjectConfig_SUPPORT_TREE_ANGLE_SLOW,
    PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER,
    PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER_ANGLE,
    PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER_DOUBLE_WALL,
    PrintObjectConfig_SUPPORT_TREE_TOP_RATE,
    PrintObjectConfig_SUPPORT_TREE_BRANCH_DISTANCE,
    PrintObjectConfig_SUPPORT_TREE_TIP_DIAMETER,
    PrintObjectConfig_THICK_BRIDGES,
    PrintObjectConfig_XY_SIZE_COMPENSATION,
    PrintObjectConfig_WIPE_INTO_OBJECTS,
    PrintObjectConfig_INTERLOCKING_BEAM,
    PrintObjectConfig_INTERLOCKING_BEAM_WIDTH,
    PrintObjectConfig_INTERLOCKING_ORIENTATION,
    PrintObjectConfig_INTERLOCKING_BEAM_LAYER_COUNT,
    PrintObjectConfig_INTERLOCKING_DEPTH,
    PrintObjectConfig_INTERLOCKING_BOUNDARY_AVOIDANCE,
};

static PyObject *py_PrintObjectConfig_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const PrintObjectConfig *cfg = (const PrintObjectConfig *) s->ptr;
    switch ((PrintObjectConfigField)(intptr_t) closure) {
    case PrintObjectConfig_BRIM_SEPARATION:                          return c->pyfuncs.PyFloat_FromDouble(cfg->brim_separation.value);
    case PrintObjectConfig_BRIM_TYPE:                                return c->pyfuncs.PyLong_FromLong   ((int) cfg->brim_type.value);
    case PrintObjectConfig_BRIM_WIDTH:                               return c->pyfuncs.PyFloat_FromDouble(cfg->brim_width.value);
    case PrintObjectConfig_DONT_SUPPORT_BRIDGES:                     return c->pyfuncs.PyBool_FromLong   (cfg->dont_support_bridges.value);
    case PrintObjectConfig_ELEFANT_FOOT_COMPENSATION:                return c->pyfuncs.PyFloat_FromDouble(cfg->elefant_foot_compensation.value);
    case PrintObjectConfig_EXTRUSION_WIDTH:                          return c->pyfuncs.PyFloat_FromDouble(cfg->extrusion_width.value);
    case PrintObjectConfig_FIRST_LAYER_ACCELERATION_OVER_RAFT:       return c->pyfuncs.PyFloat_FromDouble(cfg->first_layer_acceleration_over_raft.value);
    case PrintObjectConfig_FIRST_LAYER_SPEED_OVER_RAFT:              return c->pyfuncs.PyFloat_FromDouble(cfg->first_layer_speed_over_raft.value);
    case PrintObjectConfig_INTERFACE_SHELLS:                         return c->pyfuncs.PyBool_FromLong   (cfg->interface_shells.value);
    case PrintObjectConfig_LAYER_HEIGHT:                             return c->pyfuncs.PyFloat_FromDouble(cfg->layer_height.value);
    case PrintObjectConfig_MMU_SEGMENTED_REGION_MAX_WIDTH:           return c->pyfuncs.PyFloat_FromDouble(cfg->mmu_segmented_region_max_width.value);
    case PrintObjectConfig_MMU_SEGMENTED_REGION_INTERLOCKING_DEPTH:  return c->pyfuncs.PyFloat_FromDouble(cfg->mmu_segmented_region_interlocking_depth.value);
    case PrintObjectConfig_RAFT_CONTACT_DISTANCE:                    return c->pyfuncs.PyFloat_FromDouble(cfg->raft_contact_distance.value);
    case PrintObjectConfig_RAFT_EXPANSION:                           return c->pyfuncs.PyFloat_FromDouble(cfg->raft_expansion.value);
    case PrintObjectConfig_RAFT_FIRST_LAYER_DENSITY:                 return c->pyfuncs.PyFloat_FromDouble(cfg->raft_first_layer_density.value);
    case PrintObjectConfig_RAFT_FIRST_LAYER_EXPANSION:               return c->pyfuncs.PyFloat_FromDouble(cfg->raft_first_layer_expansion.value);
    case PrintObjectConfig_RAFT_LAYERS:                              return c->pyfuncs.PyLong_FromLong   (cfg->raft_layers.value);
    case PrintObjectConfig_SEAM_POSITION:                            return c->pyfuncs.PyLong_FromLong   ((int) cfg->seam_position.value);
    case PrintObjectConfig_STAGGERED_INNER_SEAMS:                    return c->pyfuncs.PyBool_FromLong   (cfg->staggered_inner_seams.value);
    case PrintObjectConfig_SLICE_CLOSING_RADIUS:                     return c->pyfuncs.PyFloat_FromDouble(cfg->slice_closing_radius.value);
    case PrintObjectConfig_SLICING_MODE:                             return c->pyfuncs.PyLong_FromLong   ((int) cfg->slicing_mode.value);
    case PrintObjectConfig_PERIMETER_GENERATOR:                      return c->pyfuncs.PyLong_FromLong   ((int) cfg->perimeter_generator.value);
    case PrintObjectConfig_WALL_TRANSITION_LENGTH:                   return c->pyfuncs.PyFloat_FromDouble(cfg->wall_transition_length.value);
    case PrintObjectConfig_WALL_TRANSITION_FILTER_DEVIATION:         return c->pyfuncs.PyFloat_FromDouble(cfg->wall_transition_filter_deviation.value);
    case PrintObjectConfig_WALL_TRANSITION_ANGLE:                    return c->pyfuncs.PyFloat_FromDouble(cfg->wall_transition_angle.value);
    case PrintObjectConfig_WALL_DISTRIBUTION_COUNT:                  return c->pyfuncs.PyLong_FromLong   (cfg->wall_distribution_count.value);
    case PrintObjectConfig_MIN_FEATURE_SIZE:                         return c->pyfuncs.PyFloat_FromDouble(cfg->min_feature_size.value);
    case PrintObjectConfig_MIN_BEAD_WIDTH:                           return c->pyfuncs.PyFloat_FromDouble(cfg->min_bead_width.value);
    case PrintObjectConfig_SUPPORT_MATERIAL:                         return c->pyfuncs.PyBool_FromLong   (cfg->support_material.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_AUTO:                    return c->pyfuncs.PyBool_FromLong   (cfg->support_material_auto.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_ANGLE:                   return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_angle.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_BUILDPLATE_ONLY:         return c->pyfuncs.PyBool_FromLong   (cfg->support_material_buildplate_only.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_CONTACT_DISTANCE:        return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_contact_distance.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_BOTTOM_CONTACT_DISTANCE: return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_bottom_contact_distance.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_ENFORCE_LAYERS:          return c->pyfuncs.PyLong_FromLong   (cfg->support_material_enforce_layers.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_EXTRUDER:                return c->pyfuncs.PyLong_FromLong   (cfg->support_material_extruder.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_EXTRUSION_WIDTH:         return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_extrusion_width.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_CONTACT_LOOPS: return c->pyfuncs.PyBool_FromLong   (cfg->support_material_interface_contact_loops.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_EXTRUDER:      return c->pyfuncs.PyLong_FromLong   (cfg->support_material_interface_extruder.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_LAYERS:        return c->pyfuncs.PyLong_FromLong   (cfg->support_material_interface_layers.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_BOTTOM_INTERFACE_LAYERS: return c->pyfuncs.PyLong_FromLong   (cfg->support_material_bottom_interface_layers.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_SPACING:       return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_interface_spacing.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_SPEED:         return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_interface_speed.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_PATTERN:                 return c->pyfuncs.PyLong_FromLong   ((int) cfg->support_material_pattern.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_PATTERN:       return c->pyfuncs.PyLong_FromLong   ((int) cfg->support_material_interface_pattern.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_CLOSING_RADIUS:          return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_closing_radius.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_SPACING:                 return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_spacing.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_SPEED:                   return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_speed.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_STYLE:                   return c->pyfuncs.PyLong_FromLong   ((int) cfg->support_material_style.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_SYNCHRONIZE_LAYERS:      return c->pyfuncs.PyBool_FromLong   (cfg->support_material_synchronize_layers.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_THRESHOLD:               return c->pyfuncs.PyLong_FromLong   (cfg->support_material_threshold.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_WITH_SHEATH:             return c->pyfuncs.PyBool_FromLong   (cfg->support_material_with_sheath.value);
    case PrintObjectConfig_SUPPORT_MATERIAL_XY_SPACING:              return c->pyfuncs.PyFloat_FromDouble(cfg->support_material_xy_spacing.value);
    case PrintObjectConfig_SUPPORT_TREE_ANGLE:                       return c->pyfuncs.PyFloat_FromDouble(cfg->support_tree_angle.value);
    case PrintObjectConfig_SUPPORT_TREE_ANGLE_SLOW:                  return c->pyfuncs.PyFloat_FromDouble(cfg->support_tree_angle_slow.value);
    case PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER:             return c->pyfuncs.PyFloat_FromDouble(cfg->support_tree_branch_diameter.value);
    case PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER_ANGLE:       return c->pyfuncs.PyFloat_FromDouble(cfg->support_tree_branch_diameter_angle.value);
    case PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER_DOUBLE_WALL: return c->pyfuncs.PyFloat_FromDouble(cfg->support_tree_branch_diameter_double_wall.value);
    case PrintObjectConfig_SUPPORT_TREE_TOP_RATE:                    return c->pyfuncs.PyFloat_FromDouble(cfg->support_tree_top_rate.value);
    case PrintObjectConfig_SUPPORT_TREE_BRANCH_DISTANCE:             return c->pyfuncs.PyFloat_FromDouble(cfg->support_tree_branch_distance.value);
    case PrintObjectConfig_SUPPORT_TREE_TIP_DIAMETER:                return c->pyfuncs.PyFloat_FromDouble(cfg->support_tree_tip_diameter.value);
    case PrintObjectConfig_THICK_BRIDGES:                            return c->pyfuncs.PyBool_FromLong   (cfg->thick_bridges.value);
    case PrintObjectConfig_XY_SIZE_COMPENSATION:                     return c->pyfuncs.PyFloat_FromDouble(cfg->xy_size_compensation.value);
    case PrintObjectConfig_WIPE_INTO_OBJECTS:                        return c->pyfuncs.PyBool_FromLong   (cfg->wipe_into_objects.value);
    case PrintObjectConfig_INTERLOCKING_BEAM:                        return c->pyfuncs.PyBool_FromLong   (cfg->interlocking_beam.value);
    case PrintObjectConfig_INTERLOCKING_BEAM_WIDTH:                  return c->pyfuncs.PyFloat_FromDouble(cfg->interlocking_beam_width.value);
    case PrintObjectConfig_INTERLOCKING_ORIENTATION:                 return c->pyfuncs.PyFloat_FromDouble(cfg->interlocking_orientation.value);
    case PrintObjectConfig_INTERLOCKING_BEAM_LAYER_COUNT:            return c->pyfuncs.PyLong_FromLong   (cfg->interlocking_beam_layer_count.value);
    case PrintObjectConfig_INTERLOCKING_DEPTH:                       return c->pyfuncs.PyLong_FromLong   (cfg->interlocking_depth.value);
    case PrintObjectConfig_INTERLOCKING_BOUNDARY_AVOIDANCE:          return c->pyfuncs.PyLong_FromLong   (cfg->interlocking_boundary_avoidance.value);
    }
    return nullptr;
}

static PyGetSetDef py_PrintObjectConfig_getset[] = {
    { "brim_separation",                          py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_BRIM_SEPARATION) },
    { "brim_type",                                py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_BRIM_TYPE) },
    { "brim_width",                               py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_BRIM_WIDTH) },
    { "dont_support_bridges",                     py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_DONT_SUPPORT_BRIDGES) },
    { "elefant_foot_compensation",                py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_ELEFANT_FOOT_COMPENSATION) },
    { "extrusion_width",                          py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_EXTRUSION_WIDTH) },
    { "first_layer_acceleration_over_raft",       py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_FIRST_LAYER_ACCELERATION_OVER_RAFT) },
    { "first_layer_speed_over_raft",              py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_FIRST_LAYER_SPEED_OVER_RAFT) },
    { "interface_shells",                         py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_INTERFACE_SHELLS) },
    { "layer_height",                             py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_LAYER_HEIGHT) },
    { "mmu_segmented_region_max_width",           py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_MMU_SEGMENTED_REGION_MAX_WIDTH) },
    { "mmu_segmented_region_interlocking_depth",  py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_MMU_SEGMENTED_REGION_INTERLOCKING_DEPTH) },
    { "raft_contact_distance",                    py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_RAFT_CONTACT_DISTANCE) },
    { "raft_expansion",                           py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_RAFT_EXPANSION) },
    { "raft_first_layer_density",                 py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_RAFT_FIRST_LAYER_DENSITY) },
    { "raft_first_layer_expansion",               py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_RAFT_FIRST_LAYER_EXPANSION) },
    { "raft_layers",                              py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_RAFT_LAYERS) },
    { "seam_position",                            py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SEAM_POSITION) },
    { "staggered_inner_seams",                    py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_STAGGERED_INNER_SEAMS) },
    { "slice_closing_radius",                     py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SLICE_CLOSING_RADIUS) },
    { "slicing_mode",                             py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SLICING_MODE) },
    { "perimeter_generator",                      py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_PERIMETER_GENERATOR) },
    { "wall_transition_length",                   py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_WALL_TRANSITION_LENGTH) },
    { "wall_transition_filter_deviation",         py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_WALL_TRANSITION_FILTER_DEVIATION) },
    { "wall_transition_angle",                    py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_WALL_TRANSITION_ANGLE) },
    { "wall_distribution_count",                  py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_WALL_DISTRIBUTION_COUNT) },
    { "min_feature_size",                         py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_MIN_FEATURE_SIZE) },
    { "min_bead_width",                           py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_MIN_BEAD_WIDTH) },
    { "support_material",                         py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL) },
    { "support_material_auto",                    py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_AUTO) },
    { "support_material_angle",                   py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_ANGLE) },
    { "support_material_buildplate_only",         py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_BUILDPLATE_ONLY) },
    { "support_material_contact_distance",        py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_CONTACT_DISTANCE) },
    { "support_material_bottom_contact_distance", py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_BOTTOM_CONTACT_DISTANCE) },
    { "support_material_enforce_layers",          py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_ENFORCE_LAYERS) },
    { "support_material_extruder",                py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_EXTRUDER) },
    { "support_material_extrusion_width",         py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_EXTRUSION_WIDTH) },
    { "support_material_interface_contact_loops", py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_CONTACT_LOOPS) },
    { "support_material_interface_extruder",      py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_EXTRUDER) },
    { "support_material_interface_layers",        py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_LAYERS) },
    { "support_material_bottom_interface_layers", py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_BOTTOM_INTERFACE_LAYERS) },
    { "support_material_interface_spacing",       py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_SPACING) },
    { "support_material_interface_speed",         py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_SPEED) },
    { "support_material_pattern",                 py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_PATTERN) },
    { "support_material_interface_pattern",       py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_INTERFACE_PATTERN) },
    { "support_material_closing_radius",          py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_CLOSING_RADIUS) },
    { "support_material_spacing",                 py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_SPACING) },
    { "support_material_speed",                   py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_SPEED) },
    { "support_material_style",                   py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_STYLE) },
    { "support_material_synchronize_layers",      py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_SYNCHRONIZE_LAYERS) },
    { "support_material_threshold",               py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_THRESHOLD) },
    { "support_material_with_sheath",             py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_WITH_SHEATH) },
    { "support_material_xy_spacing",              py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_MATERIAL_XY_SPACING) },
    { "support_tree_angle",                       py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_TREE_ANGLE) },
    { "support_tree_angle_slow",                  py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_TREE_ANGLE_SLOW) },
    { "support_tree_branch_diameter",             py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER) },
    { "support_tree_branch_diameter_angle",       py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER_ANGLE) },
    { "support_tree_branch_diameter_double_wall", py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_TREE_BRANCH_DIAMETER_DOUBLE_WALL) },
    { "support_tree_top_rate",                    py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_TREE_TOP_RATE) },
    { "support_tree_branch_distance",             py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_TREE_BRANCH_DISTANCE) },
    { "support_tree_tip_diameter",                py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_SUPPORT_TREE_TIP_DIAMETER) },
    { "thick_bridges",                            py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_THICK_BRIDGES) },
    { "xy_size_compensation",                     py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_XY_SIZE_COMPENSATION) },
    { "wipe_into_objects",                        py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_WIPE_INTO_OBJECTS) },
    { "interlocking_beam",                        py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_INTERLOCKING_BEAM) },
    { "interlocking_beam_width",                  py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_INTERLOCKING_BEAM_WIDTH) },
    { "interlocking_orientation",                 py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_INTERLOCKING_ORIENTATION) },
    { "interlocking_beam_layer_count",            py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_INTERLOCKING_BEAM_LAYER_COUNT) },
    { "interlocking_depth",                       py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_INTERLOCKING_DEPTH) },
    { "interlocking_boundary_avoidance",          py_PrintObjectConfig_get, nullptr, nullptr, EPTR(PrintObjectConfig_INTERLOCKING_BOUNDARY_AVOIDANCE) },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyObject *py_PrintObjectConfig_repr(PyObject *self)
{
    return py_repr_from_getset(self, py_PrintObjectConfig_getset, "PrintObjectConfig");
}

static PyType_Slot py_PrintObjectConfig_slots[] = {
    { Py_tp_getset, py_PrintObjectConfig_getset },
    { Py_tp_repr,   (void *) py_PrintObjectConfig_repr },
    { 0, nullptr },
};

static PyType_Spec py_PrintObjectConfig_spec = {
    "PrintObjectConfig",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_PrintObjectConfig_slots,
};

static PyObject *new_py_PrintObjectConfig(FFPythonContext *py_ctx, const PrintObjectConfig *config)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_PrintObjectConfigType);
    obj->py_ctx = py_ctx;
    obj->ptr = config;
    return (PyObject *) obj;
}

/*********************************************************************/
// PrintConfig scalar fields only (arrays, strings, and points are omitted).
// Order: GCodeConfig fields first, then PrintConfig's own fields.
enum PrintConfigField {
    // GCodeConfig
    PrintConfig_ARC_FITTING,
    PrintConfig_AUTOEMIT_TEMPERATURE_COMMANDS,
    PrintConfig_BED_TEMPERATURE_EXTRUDER,
    PrintConfig_BINARY_GCODE,
    PrintConfig_GCODE_DETERMINISTIC,
    PrintConfig_GCODE_ANNOTATIONS,
    PrintConfig_GCODE_COMMENTS,
    PrintConfig_GCODE_FLAVOR,
    PrintConfig_GCODE_LABEL_OBJECTS,
    PrintConfig_MAX_PRINT_SPEED,
    PrintConfig_MAX_VOLUMETRIC_SPEED,
    PrintConfig_MAX_VOLUMETRIC_EXTRUSION_RATE_SLOPE_POSITIVE,
    PrintConfig_MAX_VOLUMETRIC_EXTRUSION_RATE_SLOPE_NEGATIVE,
    PrintConfig_SEAM_GAP_DISTANCE,
    PrintConfig_SINGLE_EXTRUDER_MULTI_MATERIAL,
    PrintConfig_SINGLE_EXTRUDER_MULTI_MATERIAL_PRIMING,
    PrintConfig_WIPE_TOWER_NO_SPARSE_LAYERS,
    PrintConfig_TRAVEL_SPEED,
    PrintConfig_TRAVEL_SPEED_Z,
    PrintConfig_USE_FIRMWARE_RETRACTION,
    PrintConfig_USE_RELATIVE_E_DISTANCES,
    PrintConfig_USE_VOLUMETRIC_E,
    PrintConfig_VARIABLE_LAYER_HEIGHT,
    PrintConfig_COOLING_TUBE_RETRACTION,
    PrintConfig_COOLING_TUBE_LENGTH,
    PrintConfig_HIGH_CURRENT_ON_FILAMENT_SWAP,
    PrintConfig_PARKING_POS_RETRACTION,
    PrintConfig_REMAINING_TIMES,
    PrintConfig_SILENT_MODE,
    PrintConfig_EXTRA_LOADING_MOVE,
    PrintConfig_MULTIMATERIAL_PURGING,
    // PrintConfig own fields
    PrintConfig_AUTOMATIC_EXTRUSION_WIDTHS,
    PrintConfig_AVOID_CROSSING_CURLED_OVERHANGS,
    PrintConfig_AVOID_CROSSING_PERIMETERS,
    PrintConfig_AVOID_CROSSING_PERIMETERS_MAX_DETOUR,
    PrintConfig_BRIDGE_ACCELERATION,
    PrintConfig_COMPLETE_OBJECTS,
    PrintConfig_CONSISTENT_DIRECTION,
    PrintConfig_DEFAULT_ACCELERATION,
    PrintConfig_DRAFT_SHIELD,
    PrintConfig_DUPLICATE_DISTANCE,
    PrintConfig_EXTERNAL_PERIMETER_ACCELERATION,
    PrintConfig_EXTRUDER_CLEARANCE_HEIGHT,
    PrintConfig_EXTRUDER_CLEARANCE_RADIUS,
    PrintConfig_FIRST_LAYER_ACCELERATION,
    PrintConfig_FIRST_LAYER_EXTRUSION_WIDTH,
    PrintConfig_FIRST_LAYER_HEIGHT,
    PrintConfig_FIRST_LAYER_SPEED,
    PrintConfig_FIRST_LAYER_INFILL_SPEED,
    PrintConfig_INFILL_ACCELERATION,
    PrintConfig_INFILL_FIRST,
    PrintConfig_MAX_PRINT_HEIGHT,
    PrintConfig_MIN_SKIRT_LENGTH,
    PrintConfig_ONLY_RETRACT_WHEN_CROSSING_PERIMETERS,
    PrintConfig_OOZE_PREVENTION,
    PrintConfig_PERIMETER_ACCELERATION,
    PrintConfig_PREFER_CLOCKWISE_MOVEMENTS,
    PrintConfig_RESOLUTION,
    PrintConfig_GCODE_RESOLUTION,
    PrintConfig_SKIRT_DISTANCE,
    PrintConfig_SKIRT_HEIGHT,
    PrintConfig_SKIRTS,
    PrintConfig_SOLID_INFILL_ACCELERATION,
    PrintConfig_SPIRAL_VASE,
    PrintConfig_STANDBY_TEMPERATURE_DELTA,
    PrintConfig_THREADS,
    PrintConfig_THUMBNAILS_FORMAT,
    PrintConfig_TOP_SOLID_INFILL_ACCELERATION,
    PrintConfig_TRAVEL_ACCELERATION,
    PrintConfig_TRAVEL_SHORT_DISTANCE_ACCELERATION,
    PrintConfig_WIPE_TOWER,
    PrintConfig_WIPE_TOWER_ACCELERATION,
    PrintConfig_WIPE_TOWER_WIDTH,
    PrintConfig_WIPE_TOWER_PER_COLOR_WIPE,
    PrintConfig_WIPE_TOWER_BRIM_WIDTH,
    PrintConfig_WIPE_TOWER_CONE_ANGLE,
    PrintConfig_WIPE_TOWER_EXTRA_SPACING,
    PrintConfig_WIPE_TOWER_EXTRA_FLOW,
    PrintConfig_WIPE_TOWER_BRIDGING,
    PrintConfig_WIPE_TOWER_EXTRUDER,
    PrintConfig_WIPING_VOLUMES_USE_CUSTOM_MATRIX,
    PrintConfig_Z_OFFSET,
    PrintConfig_CFF_PERIMETER_ACCELERATION,
    PrintConfig_CFF_INFILL_ACCELERATION,
};

static PyObject *py_PrintConfig_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const PrintConfig *cfg = (const PrintConfig *) s->ptr;
    switch ((PrintConfigField)(intptr_t) closure) {
    case PrintConfig_ARC_FITTING:                                    return c->pyfuncs.PyLong_FromLong   ((int) cfg->arc_fitting.value);
    case PrintConfig_AUTOEMIT_TEMPERATURE_COMMANDS:                  return c->pyfuncs.PyBool_FromLong   (cfg->autoemit_temperature_commands.value);
    case PrintConfig_BED_TEMPERATURE_EXTRUDER:                       return c->pyfuncs.PyLong_FromLong   (cfg->bed_temperature_extruder.value);
    case PrintConfig_BINARY_GCODE:                                   return c->pyfuncs.PyBool_FromLong   (cfg->binary_gcode.value);
    case PrintConfig_GCODE_DETERMINISTIC:                            return c->pyfuncs.PyBool_FromLong   (cfg->gcode_deterministic.value);
    case PrintConfig_GCODE_ANNOTATIONS:                              return c->pyfuncs.PyBool_FromLong   (cfg->gcode_annotations.value);
    case PrintConfig_GCODE_COMMENTS:                                 return c->pyfuncs.PyBool_FromLong   (cfg->gcode_comments.value);
    case PrintConfig_GCODE_FLAVOR:                                   return c->pyfuncs.PyLong_FromLong   ((int) cfg->gcode_flavor.value);
    case PrintConfig_GCODE_LABEL_OBJECTS:                            return c->pyfuncs.PyLong_FromLong   ((int) cfg->gcode_label_objects.value);
    case PrintConfig_MAX_PRINT_SPEED:                                return c->pyfuncs.PyFloat_FromDouble(cfg->max_print_speed.value);
    case PrintConfig_MAX_VOLUMETRIC_SPEED:                           return c->pyfuncs.PyFloat_FromDouble(cfg->max_volumetric_speed.value);
    case PrintConfig_MAX_VOLUMETRIC_EXTRUSION_RATE_SLOPE_POSITIVE:   return c->pyfuncs.PyFloat_FromDouble(cfg->max_volumetric_extrusion_rate_slope_positive.value);
    case PrintConfig_MAX_VOLUMETRIC_EXTRUSION_RATE_SLOPE_NEGATIVE:   return c->pyfuncs.PyFloat_FromDouble(cfg->max_volumetric_extrusion_rate_slope_negative.value);
    case PrintConfig_SEAM_GAP_DISTANCE:                              return c->pyfuncs.PyFloat_FromDouble(cfg->seam_gap_distance.value);
    case PrintConfig_SINGLE_EXTRUDER_MULTI_MATERIAL:                 return c->pyfuncs.PyBool_FromLong   (cfg->single_extruder_multi_material.value);
    case PrintConfig_SINGLE_EXTRUDER_MULTI_MATERIAL_PRIMING:         return c->pyfuncs.PyBool_FromLong   (cfg->single_extruder_multi_material_priming.value);
    case PrintConfig_WIPE_TOWER_NO_SPARSE_LAYERS:                    return c->pyfuncs.PyBool_FromLong   (cfg->wipe_tower_no_sparse_layers.value);
    case PrintConfig_TRAVEL_SPEED:                                   return c->pyfuncs.PyFloat_FromDouble(cfg->travel_speed.value);
    case PrintConfig_TRAVEL_SPEED_Z:                                 return c->pyfuncs.PyFloat_FromDouble(cfg->travel_speed_z.value);
    case PrintConfig_USE_FIRMWARE_RETRACTION:                        return c->pyfuncs.PyBool_FromLong   (cfg->use_firmware_retraction.value);
    case PrintConfig_USE_RELATIVE_E_DISTANCES:                       return c->pyfuncs.PyBool_FromLong   (cfg->use_relative_e_distances.value);
    case PrintConfig_USE_VOLUMETRIC_E:                               return c->pyfuncs.PyBool_FromLong   (cfg->use_volumetric_e.value);
    case PrintConfig_VARIABLE_LAYER_HEIGHT:                          return c->pyfuncs.PyBool_FromLong   (cfg->variable_layer_height.value);
    case PrintConfig_COOLING_TUBE_RETRACTION:                        return c->pyfuncs.PyFloat_FromDouble(cfg->cooling_tube_retraction.value);
    case PrintConfig_COOLING_TUBE_LENGTH:                            return c->pyfuncs.PyFloat_FromDouble(cfg->cooling_tube_length.value);
    case PrintConfig_HIGH_CURRENT_ON_FILAMENT_SWAP:                  return c->pyfuncs.PyBool_FromLong   (cfg->high_current_on_filament_swap.value);
    case PrintConfig_PARKING_POS_RETRACTION:                         return c->pyfuncs.PyFloat_FromDouble(cfg->parking_pos_retraction.value);
    case PrintConfig_REMAINING_TIMES:                                return c->pyfuncs.PyBool_FromLong   (cfg->remaining_times.value);
    case PrintConfig_SILENT_MODE:                                    return c->pyfuncs.PyBool_FromLong   (cfg->silent_mode.value);
    case PrintConfig_EXTRA_LOADING_MOVE:                             return c->pyfuncs.PyFloat_FromDouble(cfg->extra_loading_move.value);
    case PrintConfig_MULTIMATERIAL_PURGING:                          return c->pyfuncs.PyFloat_FromDouble(cfg->multimaterial_purging.value);
    case PrintConfig_AUTOMATIC_EXTRUSION_WIDTHS:                     return c->pyfuncs.PyBool_FromLong   (cfg->automatic_extrusion_widths.value);
    case PrintConfig_AVOID_CROSSING_CURLED_OVERHANGS:                return c->pyfuncs.PyBool_FromLong   (cfg->avoid_crossing_curled_overhangs.value);
    case PrintConfig_AVOID_CROSSING_PERIMETERS:                      return c->pyfuncs.PyBool_FromLong   (cfg->avoid_crossing_perimeters.value);
    case PrintConfig_AVOID_CROSSING_PERIMETERS_MAX_DETOUR:           return c->pyfuncs.PyFloat_FromDouble(cfg->avoid_crossing_perimeters_max_detour.value);
    case PrintConfig_BRIDGE_ACCELERATION:                            return c->pyfuncs.PyFloat_FromDouble(cfg->bridge_acceleration.value);
    case PrintConfig_COMPLETE_OBJECTS:                               return c->pyfuncs.PyBool_FromLong   (cfg->complete_objects.value);
    case PrintConfig_CONSISTENT_DIRECTION:                           return c->pyfuncs.PyBool_FromLong   (cfg->consistent_direction.value);
    case PrintConfig_DEFAULT_ACCELERATION:                           return c->pyfuncs.PyFloat_FromDouble(cfg->default_acceleration.value);
    case PrintConfig_DRAFT_SHIELD:                                   return c->pyfuncs.PyLong_FromLong   ((int) cfg->draft_shield.value);
    case PrintConfig_DUPLICATE_DISTANCE:                             return c->pyfuncs.PyFloat_FromDouble(cfg->duplicate_distance.value);
    case PrintConfig_EXTERNAL_PERIMETER_ACCELERATION:                return c->pyfuncs.PyFloat_FromDouble(cfg->external_perimeter_acceleration.value);
    case PrintConfig_EXTRUDER_CLEARANCE_HEIGHT:                      return c->pyfuncs.PyFloat_FromDouble(cfg->extruder_clearance_height.value);
    case PrintConfig_EXTRUDER_CLEARANCE_RADIUS:                      return c->pyfuncs.PyFloat_FromDouble(cfg->extruder_clearance_radius.value);
    case PrintConfig_FIRST_LAYER_ACCELERATION:                       return c->pyfuncs.PyFloat_FromDouble(cfg->first_layer_acceleration.value);
    case PrintConfig_FIRST_LAYER_EXTRUSION_WIDTH:                    return c->pyfuncs.PyFloat_FromDouble(cfg->first_layer_extrusion_width.value);
    case PrintConfig_FIRST_LAYER_HEIGHT:                             return c->pyfuncs.PyFloat_FromDouble(cfg->first_layer_height.value);
    case PrintConfig_FIRST_LAYER_SPEED:                              return c->pyfuncs.PyFloat_FromDouble(cfg->first_layer_speed.value);
    case PrintConfig_FIRST_LAYER_INFILL_SPEED:                       return c->pyfuncs.PyFloat_FromDouble(cfg->first_layer_infill_speed.value);
    case PrintConfig_INFILL_ACCELERATION:                            return c->pyfuncs.PyFloat_FromDouble(cfg->infill_acceleration.value);
    case PrintConfig_INFILL_FIRST:                                   return c->pyfuncs.PyBool_FromLong   (cfg->infill_first.value);
    case PrintConfig_MAX_PRINT_HEIGHT:                               return c->pyfuncs.PyFloat_FromDouble(cfg->max_print_height.value);
    case PrintConfig_MIN_SKIRT_LENGTH:                               return c->pyfuncs.PyFloat_FromDouble(cfg->min_skirt_length.value);
    case PrintConfig_ONLY_RETRACT_WHEN_CROSSING_PERIMETERS:          return c->pyfuncs.PyBool_FromLong   (cfg->only_retract_when_crossing_perimeters.value);
    case PrintConfig_OOZE_PREVENTION:                                return c->pyfuncs.PyBool_FromLong   (cfg->ooze_prevention.value);
    case PrintConfig_PERIMETER_ACCELERATION:                         return c->pyfuncs.PyFloat_FromDouble(cfg->perimeter_acceleration.value);
    case PrintConfig_PREFER_CLOCKWISE_MOVEMENTS:                     return c->pyfuncs.PyBool_FromLong   (cfg->prefer_clockwise_movements.value);
    case PrintConfig_RESOLUTION:                                     return c->pyfuncs.PyFloat_FromDouble(cfg->resolution.value);
    case PrintConfig_GCODE_RESOLUTION:                               return c->pyfuncs.PyFloat_FromDouble(cfg->gcode_resolution.value);
    case PrintConfig_SKIRT_DISTANCE:                                 return c->pyfuncs.PyFloat_FromDouble(cfg->skirt_distance.value);
    case PrintConfig_SKIRT_HEIGHT:                                   return c->pyfuncs.PyLong_FromLong   (cfg->skirt_height.value);
    case PrintConfig_SKIRTS:                                         return c->pyfuncs.PyLong_FromLong   (cfg->skirts.value);
    case PrintConfig_SOLID_INFILL_ACCELERATION:                      return c->pyfuncs.PyFloat_FromDouble(cfg->solid_infill_acceleration.value);
    case PrintConfig_SPIRAL_VASE:                                    return c->pyfuncs.PyBool_FromLong   (cfg->spiral_vase.value);
    case PrintConfig_STANDBY_TEMPERATURE_DELTA:                      return c->pyfuncs.PyLong_FromLong   (cfg->standby_temperature_delta.value);
    case PrintConfig_THREADS:                                        return c->pyfuncs.PyLong_FromLong   (cfg->threads.value);
    case PrintConfig_THUMBNAILS_FORMAT:                              return c->pyfuncs.PyLong_FromLong   ((int) cfg->thumbnails_format.value);
    case PrintConfig_TOP_SOLID_INFILL_ACCELERATION:                  return c->pyfuncs.PyFloat_FromDouble(cfg->top_solid_infill_acceleration.value);
    case PrintConfig_TRAVEL_ACCELERATION:                            return c->pyfuncs.PyFloat_FromDouble(cfg->travel_acceleration.value);
    case PrintConfig_TRAVEL_SHORT_DISTANCE_ACCELERATION:             return c->pyfuncs.PyFloat_FromDouble(cfg->travel_short_distance_acceleration.value);
    case PrintConfig_WIPE_TOWER:                                     return c->pyfuncs.PyBool_FromLong   (cfg->wipe_tower.value);
    case PrintConfig_WIPE_TOWER_ACCELERATION:                        return c->pyfuncs.PyFloat_FromDouble(cfg->wipe_tower_acceleration.value);
    case PrintConfig_WIPE_TOWER_WIDTH:                               return c->pyfuncs.PyFloat_FromDouble(cfg->wipe_tower_width.value);
    case PrintConfig_WIPE_TOWER_PER_COLOR_WIPE:                      return c->pyfuncs.PyFloat_FromDouble(cfg->wipe_tower_per_color_wipe.value);
    case PrintConfig_WIPE_TOWER_BRIM_WIDTH:                          return c->pyfuncs.PyFloat_FromDouble(cfg->wipe_tower_brim_width.value);
    case PrintConfig_WIPE_TOWER_CONE_ANGLE:                          return c->pyfuncs.PyFloat_FromDouble(cfg->wipe_tower_cone_angle.value);
    case PrintConfig_WIPE_TOWER_EXTRA_SPACING:                       return c->pyfuncs.PyFloat_FromDouble(cfg->wipe_tower_extra_spacing.value);
    case PrintConfig_WIPE_TOWER_EXTRA_FLOW:                          return c->pyfuncs.PyFloat_FromDouble(cfg->wipe_tower_extra_flow.value);
    case PrintConfig_WIPE_TOWER_BRIDGING:                            return c->pyfuncs.PyFloat_FromDouble(cfg->wipe_tower_bridging.value);
    case PrintConfig_WIPE_TOWER_EXTRUDER:                            return c->pyfuncs.PyLong_FromLong   (cfg->wipe_tower_extruder.value);
    case PrintConfig_WIPING_VOLUMES_USE_CUSTOM_MATRIX:               return c->pyfuncs.PyBool_FromLong   (cfg->wiping_volumes_use_custom_matrix.value);
    case PrintConfig_Z_OFFSET:                                       return c->pyfuncs.PyFloat_FromDouble(cfg->z_offset.value);
    case PrintConfig_CFF_PERIMETER_ACCELERATION:                     return c->pyfuncs.PyFloat_FromDouble(cfg->cff_perimeter_acceleration.value);
    case PrintConfig_CFF_INFILL_ACCELERATION:                        return c->pyfuncs.PyFloat_FromDouble(cfg->cff_infill_acceleration.value);
    }
    return nullptr;
}

static PyGetSetDef py_PrintConfig_getset[] = {
    // GCodeConfig
    { "arc_fitting",                                  py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_ARC_FITTING) },
    { "autoemit_temperature_commands",                py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_AUTOEMIT_TEMPERATURE_COMMANDS) },
    { "bed_temperature_extruder",                     py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_BED_TEMPERATURE_EXTRUDER) },
    { "binary_gcode",                                 py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_BINARY_GCODE) },
    { "gcode_deterministic",                          py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_GCODE_DETERMINISTIC) },
    { "gcode_annotations",                            py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_GCODE_ANNOTATIONS) },
    { "gcode_comments",                               py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_GCODE_COMMENTS) },
    { "gcode_flavor",                                 py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_GCODE_FLAVOR) },
    { "gcode_label_objects",                          py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_GCODE_LABEL_OBJECTS) },
    { "max_print_speed",                              py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_MAX_PRINT_SPEED) },
    { "max_volumetric_speed",                         py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_MAX_VOLUMETRIC_SPEED) },
    { "max_volumetric_extrusion_rate_slope_positive", py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_MAX_VOLUMETRIC_EXTRUSION_RATE_SLOPE_POSITIVE) },
    { "max_volumetric_extrusion_rate_slope_negative", py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_MAX_VOLUMETRIC_EXTRUSION_RATE_SLOPE_NEGATIVE) },
    { "seam_gap_distance",                            py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SEAM_GAP_DISTANCE) },
    { "single_extruder_multi_material",               py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SINGLE_EXTRUDER_MULTI_MATERIAL) },
    { "single_extruder_multi_material_priming",       py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SINGLE_EXTRUDER_MULTI_MATERIAL_PRIMING) },
    { "wipe_tower_no_sparse_layers",                  py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_NO_SPARSE_LAYERS) },
    { "travel_speed",                                 py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_TRAVEL_SPEED) },
    { "travel_speed_z",                               py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_TRAVEL_SPEED_Z) },
    { "use_firmware_retraction",                      py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_USE_FIRMWARE_RETRACTION) },
    { "use_relative_e_distances",                     py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_USE_RELATIVE_E_DISTANCES) },
    { "use_volumetric_e",                             py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_USE_VOLUMETRIC_E) },
    { "variable_layer_height",                        py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_VARIABLE_LAYER_HEIGHT) },
    { "cooling_tube_retraction",                      py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_COOLING_TUBE_RETRACTION) },
    { "cooling_tube_length",                          py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_COOLING_TUBE_LENGTH) },
    { "high_current_on_filament_swap",                py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_HIGH_CURRENT_ON_FILAMENT_SWAP) },
    { "parking_pos_retraction",                       py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_PARKING_POS_RETRACTION) },
    { "remaining_times",                              py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_REMAINING_TIMES) },
    { "silent_mode",                                  py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SILENT_MODE) },
    { "extra_loading_move",                           py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_EXTRA_LOADING_MOVE) },
    { "multimaterial_purging",                        py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_MULTIMATERIAL_PURGING) },
    // PrintConfig own fields
    { "automatic_extrusion_widths",                   py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_AUTOMATIC_EXTRUSION_WIDTHS) },
    { "avoid_crossing_curled_overhangs",              py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_AVOID_CROSSING_CURLED_OVERHANGS) },
    { "avoid_crossing_perimeters",                    py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_AVOID_CROSSING_PERIMETERS) },
    { "avoid_crossing_perimeters_max_detour",         py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_AVOID_CROSSING_PERIMETERS_MAX_DETOUR) },
    { "bridge_acceleration",                          py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_BRIDGE_ACCELERATION) },
    { "complete_objects",                             py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_COMPLETE_OBJECTS) },
    { "consistent_direction",                         py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_CONSISTENT_DIRECTION) },
    { "default_acceleration",                         py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_DEFAULT_ACCELERATION) },
    { "draft_shield",                                 py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_DRAFT_SHIELD) },
    { "duplicate_distance",                           py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_DUPLICATE_DISTANCE) },
    { "external_perimeter_acceleration",              py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_EXTERNAL_PERIMETER_ACCELERATION) },
    { "extruder_clearance_height",                    py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_EXTRUDER_CLEARANCE_HEIGHT) },
    { "extruder_clearance_radius",                    py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_EXTRUDER_CLEARANCE_RADIUS) },
    { "first_layer_acceleration",                     py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_FIRST_LAYER_ACCELERATION) },
    { "first_layer_extrusion_width",                  py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_FIRST_LAYER_EXTRUSION_WIDTH) },
    { "first_layer_height",                           py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_FIRST_LAYER_HEIGHT) },
    { "first_layer_speed",                            py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_FIRST_LAYER_SPEED) },
    { "first_layer_infill_speed",                     py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_FIRST_LAYER_INFILL_SPEED) },
    { "infill_acceleration",                          py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_INFILL_ACCELERATION) },
    { "infill_first",                                 py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_INFILL_FIRST) },
    { "max_print_height",                             py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_MAX_PRINT_HEIGHT) },
    { "min_skirt_length",                             py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_MIN_SKIRT_LENGTH) },
    { "only_retract_when_crossing_perimeters",        py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_ONLY_RETRACT_WHEN_CROSSING_PERIMETERS) },
    { "ooze_prevention",                              py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_OOZE_PREVENTION) },
    { "perimeter_acceleration",                       py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_PERIMETER_ACCELERATION) },
    { "prefer_clockwise_movements",                   py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_PREFER_CLOCKWISE_MOVEMENTS) },
    { "resolution",                                   py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_RESOLUTION) },
    { "gcode_resolution",                             py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_GCODE_RESOLUTION) },
    { "skirt_distance",                               py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SKIRT_DISTANCE) },
    { "skirt_height",                                 py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SKIRT_HEIGHT) },
    { "skirts",                                       py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SKIRTS) },
    { "solid_infill_acceleration",                    py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SOLID_INFILL_ACCELERATION) },
    { "spiral_vase",                                  py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_SPIRAL_VASE) },
    { "standby_temperature_delta",                    py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_STANDBY_TEMPERATURE_DELTA) },
    { "threads",                                      py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_THREADS) },
    { "thumbnails_format",                            py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_THUMBNAILS_FORMAT) },
    { "top_solid_infill_acceleration",                py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_TOP_SOLID_INFILL_ACCELERATION) },
    { "travel_acceleration",                          py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_TRAVEL_ACCELERATION) },
    { "travel_short_distance_acceleration",           py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_TRAVEL_SHORT_DISTANCE_ACCELERATION) },
    { "wipe_tower",                                   py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER) },
    { "wipe_tower_acceleration",                      py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_ACCELERATION) },
    { "wipe_tower_width",                             py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_WIDTH) },
    { "wipe_tower_per_color_wipe",                    py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_PER_COLOR_WIPE) },
    { "wipe_tower_brim_width",                        py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_BRIM_WIDTH) },
    { "wipe_tower_cone_angle",                        py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_CONE_ANGLE) },
    { "wipe_tower_extra_spacing",                     py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_EXTRA_SPACING) },
    { "wipe_tower_extra_flow",                        py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_EXTRA_FLOW) },
    { "wipe_tower_bridging",                          py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_BRIDGING) },
    { "wipe_tower_extruder",                          py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPE_TOWER_EXTRUDER) },
    { "wiping_volumes_use_custom_matrix",             py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_WIPING_VOLUMES_USE_CUSTOM_MATRIX) },
    { "z_offset",                                     py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_Z_OFFSET) },
    { "cff_perimeter_acceleration",                   py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_CFF_PERIMETER_ACCELERATION) },
    { "cff_infill_acceleration",                      py_PrintConfig_get, nullptr, nullptr, EPTR(PrintConfig_CFF_INFILL_ACCELERATION) },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyObject *py_PrintConfig_repr(PyObject *self)
{
    return py_repr_from_getset(self, py_PrintConfig_getset, "PrintConfig");
}

static PyType_Slot py_PrintConfig_slots[] = {
    { Py_tp_getset, py_PrintConfig_getset },
    { Py_tp_repr,   (void *) py_PrintConfig_repr },
    { 0, nullptr },
};

static PyType_Spec py_PrintConfig_spec = {
    "PrintConfig",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_PrintConfig_slots,
};

static PyObject *new_py_PrintConfig(FFPythonContext *py_ctx, const PrintConfig *config)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_PrintConfigType);
    obj->py_ctx = py_ctx;
    obj->ptr = config;
    return (PyObject *) obj;
}

/*********************************************************************/
// Polygon: wraps const Polygon *, exposes points as sequence of (x, y) tuples.
static Py_ssize_t py_Polygon_mp_length(PyObject *self)
{
    const Polygon *polygon = (const Polygon *) ((py_wrapper *) self)->ptr;
    return (Py_ssize_t) polygon->points.size();
}

static PyObject *py_Polygon_mp_subscript(PyObject *self, PyObject *key)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    PythonFunctions *pyfuncs = &c->pyfuncs;
    const Polygon *polygon = (const Polygon *) s->ptr;
    long idx = pyfuncs->PyLong_AsLong(key);
    if (idx < 0)
        idx += (long) polygon->points.size();
    if (idx < 0 || idx >= (long) polygon->points.size()) {
        pyfuncs->PyErr_SetString(c->PyExc_IndexError, "Polygon index out of range");
        return nullptr;
    }
    const Point &pt = polygon->points[idx];
    PyObject *tuple = pyfuncs->PyTuple_New(2);
    pyfuncs->PyTuple_SetItem(tuple, 0, pyfuncs->PyLong_FromLong(pt.x()));
    pyfuncs->PyTuple_SetItem(tuple, 1, pyfuncs->PyLong_FromLong(pt.y()));
    return tuple;
}

static PyObject *py_Polygon_repr(PyObject *self)
{
    py_wrapper *s = (py_wrapper *) self;
    const Polygon *polygon = (const Polygon *) s->ptr;
    std::string result = "Polygon([";
    for (size_t i = 0; i < polygon->points.size(); i++) {
        if (i > 0)
            result += ", ";
        char buf[64];
        snprintf(buf, sizeof(buf), "(%d, %d)", (int) polygon->points[i].x(), (int) polygon->points[i].y());
        result += buf;
    }
    result += "])";
    return s->py_ctx->pyfuncs.PyUnicode_FromString(result.c_str());
}

static PyType_Slot py_Polygon_slots[] = {
    { Py_mp_length,    (void *) py_Polygon_mp_length },
    { Py_mp_subscript, (void *) py_Polygon_mp_subscript },
    { Py_tp_repr,      (void *) py_Polygon_repr },
    { 0, nullptr },
};

static PyType_Spec py_Polygon_spec = {
    "Polygon",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_Polygon_slots,
};

static PyObject *new_py_Polygon(FFPythonContext *py_ctx, const Polygon *polygon)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_PolygonType);
    obj->py_ctx = py_ctx;
    obj->ptr = polygon;
    return (PyObject *) obj;
}

/*********************************************************************/
// Polygons: wraps const Polygons *, exposes as sequence of Polygon.
static Py_ssize_t py_Polygons_mp_length(PyObject *self)
{
    const Polygons *polygons = (const Polygons *) ((py_wrapper *) self)->ptr;
    return (Py_ssize_t) polygons->size();
}

static PyObject *py_Polygons_mp_subscript(PyObject *self, PyObject *key)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    PythonFunctions *pyfuncs = &c->pyfuncs;
    const Polygons *polygons = (const Polygons *) s->ptr;
    long idx = pyfuncs->PyLong_AsLong(key);
    if (idx < 0)
        idx += (long) polygons->size();
    if (idx < 0 || idx >= (long) polygons->size()) {
        pyfuncs->PyErr_SetString(c->PyExc_IndexError, "Polygons index out of range");
        return nullptr;
    }
    return new_py_Polygon(c, &(*polygons)[idx]);
}

static PyObject *py_Polygons_repr(PyObject *self)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    PythonFunctions *pyfuncs = &c->pyfuncs;
    const Polygons *polygons = (const Polygons *) s->ptr;
    std::string result = "Polygons([";
    for (size_t i = 0; i < polygons->size(); i++) {
        if (i > 0)
            result += ", ";
        PyObject *poly = new_py_Polygon(c, &(*polygons)[i]);
        PyObject *repr = pyfuncs->PyObject_Repr(poly);
        Py_ssize_t size;
        const char *str = pyfuncs->PyUnicode_AsUTF8AndSize(repr, &size);
        if (str)
            result.append(str, size);
        pyfuncs->Py_DecRef(repr);
        pyfuncs->Py_DecRef(poly);
    }
    result += "])";
    return pyfuncs->PyUnicode_FromString(result.c_str());
}

static PyType_Slot py_Polygons_slots[] = {
    { Py_mp_length,    (void *) py_Polygons_mp_length },
    { Py_mp_subscript, (void *) py_Polygons_mp_subscript },
    { Py_tp_repr,      (void *) py_Polygons_repr },
    { 0, nullptr },
};

static PyType_Spec py_Polygons_spec = {
    "Polygons",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_Polygons_slots,
};

static PyObject *new_py_Polygons(FFPythonContext *py_ctx, const Polygons *polygons)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_PolygonsType);
    obj->py_ctx = py_ctx;
    obj->ptr = polygons;
    return (PyObject *) obj;
}

/*********************************************************************/
// ExPolygon: wraps const ExPolygon *, exposes contour (Polygon) and holes (Polygons).
enum ExPolygonField {
    ExPolygon_CONTOUR,
    ExPolygon_HOLES,
};

static PyObject *py_ExPolygon_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const ExPolygon *expolygon = (const ExPolygon *) s->ptr;
    switch ((ExPolygonField)(intptr_t) closure) {
    case ExPolygon_CONTOUR: return new_py_Polygon (c, &expolygon->contour);
    case ExPolygon_HOLES:   return new_py_Polygons(c, &expolygon->holes);
    }
    return nullptr;
}

static PyGetSetDef py_ExPolygon_getset[] = {
    { "contour", py_ExPolygon_get, nullptr, nullptr, EPTR(ExPolygon_CONTOUR) },
    { "holes",   py_ExPolygon_get, nullptr, nullptr, EPTR(ExPolygon_HOLES) },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyObject *py_ExPolygon_repr(PyObject *self)
{
    return py_repr_from_getset(self, py_ExPolygon_getset, "ExPolygon");
}

static PyType_Slot py_ExPolygon_slots[] = {
    { Py_tp_getset, py_ExPolygon_getset },
    { Py_tp_repr,   (void *) py_ExPolygon_repr },
    { 0, nullptr },
};

static PyType_Spec py_ExPolygon_spec = {
    "ExPolygon",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_ExPolygon_slots,
};

static PyObject *new_py_ExPolygon(FFPythonContext *py_ctx, const ExPolygon *expolygon)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_ExPolygonType);
    obj->py_ctx = py_ctx;
    obj->ptr = expolygon;
    return (PyObject *) obj;
}

/*********************************************************************/
// ExPolygons: wraps const ExPolygons *, exposes as sequence of ExPolygon.
static Py_ssize_t py_ExPolygons_mp_length(PyObject *self)
{
    const ExPolygons *expolygons = (const ExPolygons *) ((py_wrapper *) self)->ptr;
    return (Py_ssize_t) expolygons->size();
}

static PyObject *py_ExPolygons_mp_subscript(PyObject *self, PyObject *key)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    PythonFunctions *pyfuncs = &c->pyfuncs;
    const ExPolygons *expolygons = (const ExPolygons *) s->ptr;
    long idx = pyfuncs->PyLong_AsLong(key);
    if (idx < 0)
        idx += (long) expolygons->size();
    if (idx < 0 || idx >= (long) expolygons->size()) {
        pyfuncs->PyErr_SetString(c->PyExc_IndexError, "ExPolygons index out of range");
        return nullptr;
    }
    return new_py_ExPolygon(c, &(*expolygons)[idx]);
}

static PyObject *py_ExPolygons_repr(PyObject *self)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    PythonFunctions *pyfuncs = &c->pyfuncs;
    const ExPolygons *expolygons = (const ExPolygons *) s->ptr;
    std::string result = "ExPolygons([";
    for (size_t i = 0; i < expolygons->size(); i++) {
        if (i > 0)
            result += ", ";
        PyObject *expoly = new_py_ExPolygon(c, &(*expolygons)[i]);
        PyObject *repr = pyfuncs->PyObject_Repr(expoly);
        Py_ssize_t size;
        const char *str = pyfuncs->PyUnicode_AsUTF8AndSize(repr, &size);
        if (str)
            result.append(str, size);
        pyfuncs->Py_DecRef(repr);
        pyfuncs->Py_DecRef(expoly);
    }
    result += "])";
    return pyfuncs->PyUnicode_FromString(result.c_str());
}

static PyType_Slot py_ExPolygons_slots[] = {
    { Py_mp_length,    (void *) py_ExPolygons_mp_length },
    { Py_mp_subscript, (void *) py_ExPolygons_mp_subscript },
    { Py_tp_repr,      (void *) py_ExPolygons_repr },
    { 0, nullptr },
};

static PyType_Spec py_ExPolygons_spec = {
    "ExPolygons",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_ExPolygons_slots,
};

static PyObject *new_py_ExPolygons(FFPythonContext *py_ctx, const ExPolygons *expolygons)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_ExPolygonsType);
    obj->py_ctx = py_ctx;
    obj->ptr = expolygons;
    return (PyObject *) obj;
}

/*********************************************************************/
// Surface: wraps const Surface *, exposes all fields and predicate methods.
// Order matches Surface class declaration order in Surface.hpp.
enum SurfaceField {
    Surface_SURFACE_TYPE,
    Surface_EXPOLYGON,
    Surface_THICKNESS,
    Surface_THICKNESS_LAYERS,
    Surface_BRIDGE_ANGLE,
    Surface_EXTRA_PERIMETERS,
    Surface_AREA,
    Surface_EMPTY,
    Surface_IS_TOP,
    Surface_IS_BOTTOM,
    Surface_IS_BRIDGE,
    Surface_IS_EXTERNAL,
    Surface_IS_INTERNAL,
    Surface_IS_SOLID,
    Surface_IS_CFF,
};

static PyObject *py_Surface_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const Surface *surface = (const Surface *) s->ptr;
    switch ((SurfaceField)(intptr_t) closure) {
    case Surface_SURFACE_TYPE:    return c->pyfuncs.PyLong_FromLong  ((int) surface->surface_type);
    case Surface_EXPOLYGON:       return new_py_ExPolygon(c, &surface->expolygon);
    case Surface_THICKNESS:       return c->pyfuncs.PyFloat_FromDouble(surface->thickness);
    case Surface_THICKNESS_LAYERS:return c->pyfuncs.PyLong_FromLong  (surface->thickness_layers);
    case Surface_BRIDGE_ANGLE:    return c->pyfuncs.PyFloat_FromDouble(surface->bridge_angle);
    case Surface_EXTRA_PERIMETERS:return c->pyfuncs.PyLong_FromLong  (surface->extra_perimeters);
    case Surface_AREA:            return c->pyfuncs.PyFloat_FromDouble(surface->area());
    case Surface_EMPTY:           return c->pyfuncs.PyBool_FromLong   (surface->empty());
    case Surface_IS_TOP:          return c->pyfuncs.PyBool_FromLong   (surface->is_top());
    case Surface_IS_BOTTOM:       return c->pyfuncs.PyBool_FromLong   (surface->is_bottom());
    case Surface_IS_BRIDGE:       return c->pyfuncs.PyBool_FromLong   (surface->is_bridge());
    case Surface_IS_EXTERNAL:     return c->pyfuncs.PyBool_FromLong   (surface->is_external());
    case Surface_IS_INTERNAL:     return c->pyfuncs.PyBool_FromLong   (surface->is_internal());
    case Surface_IS_SOLID:        return c->pyfuncs.PyBool_FromLong   (surface->is_solid());
    case Surface_IS_CFF:          return c->pyfuncs.PyBool_FromLong   (surface->is_cff());
    }
    return nullptr;
}

static PyGetSetDef py_Surface_getset[] = {
    { "surface_type",     py_Surface_get, nullptr, nullptr, EPTR(Surface_SURFACE_TYPE) },
    { "expolygon",        py_Surface_get, nullptr, nullptr, EPTR(Surface_EXPOLYGON) },
    { "thickness",        py_Surface_get, nullptr, nullptr, EPTR(Surface_THICKNESS) },
    { "thickness_layers", py_Surface_get, nullptr, nullptr, EPTR(Surface_THICKNESS_LAYERS) },
    { "bridge_angle",     py_Surface_get, nullptr, nullptr, EPTR(Surface_BRIDGE_ANGLE) },
    { "extra_perimeters", py_Surface_get, nullptr, nullptr, EPTR(Surface_EXTRA_PERIMETERS) },
    { "area",             py_Surface_get, nullptr, nullptr, EPTR(Surface_AREA) },
    { "empty",            py_Surface_get, nullptr, nullptr, EPTR(Surface_EMPTY) },
    { "is_top",           py_Surface_get, nullptr, nullptr, EPTR(Surface_IS_TOP) },
    { "is_bottom",        py_Surface_get, nullptr, nullptr, EPTR(Surface_IS_BOTTOM) },
    { "is_bridge",        py_Surface_get, nullptr, nullptr, EPTR(Surface_IS_BRIDGE) },
    { "is_external",      py_Surface_get, nullptr, nullptr, EPTR(Surface_IS_EXTERNAL) },
    { "is_internal",      py_Surface_get, nullptr, nullptr, EPTR(Surface_IS_INTERNAL) },
    { "is_solid",         py_Surface_get, nullptr, nullptr, EPTR(Surface_IS_SOLID) },
    { "is_cff",           py_Surface_get, nullptr, nullptr, EPTR(Surface_IS_CFF) },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyObject *py_Surface_repr(PyObject *self)
{
    return py_repr_from_getset(self, py_Surface_getset, "Surface");
}

static PyType_Slot py_Surface_slots[] = {
    { Py_tp_getset, py_Surface_getset },
    { Py_tp_repr,   (void *) py_Surface_repr },
    { 0, nullptr },
};

static PyType_Spec py_Surface_spec = {
    "Surface",
    (int) sizeof(py_wrapper),
    0,
    Py_TPFLAGS_DEFAULT,
    py_Surface_slots,
};

/*********************************************************************/
// Order matches PerimeterGenerator::Parameters field declaration order.
enum ParametersField {
    Parameters_LAYER_HEIGHT,
    Parameters_LAYER_ID,
    Parameters_PERIMETER_FLOW,
    Parameters_EXT_PERIMETER_FLOW,
    Parameters_OVERHANG_FLOW,
    Parameters_SOLID_INFILL_FLOW,
    Parameters_CFF_PERIMETER_FLOW,
    Parameters_CFF_INFILL_FLOW,
    Parameters_CONFIG,
    Parameters_OBJECT_CONFIG,
    Parameters_PRINT_CONFIG,
    Parameters_SPIRAL_VASE,
    Parameters_SCALED_RESOLUTION,
    Parameters_EXT_MM3_PER_MM,
    Parameters_MM3_PER_MM,
    Parameters_MM3_PER_MM_OVERHANG,
};

static PyObject *py_Parameters_get(PyObject *self, void *closure)
{
    py_wrapper *s = (py_wrapper *) self;
    FFPythonContext *c = s->py_ctx;
    const PerimeterGenerator::Parameters *params = (const PerimeterGenerator::Parameters *) s->ptr;
    switch ((ParametersField)(intptr_t) closure) {
    case Parameters_LAYER_HEIGHT:        return c->pyfuncs.PyFloat_FromDouble(params->layer_height);
    case Parameters_LAYER_ID:            return c->pyfuncs.PyLong_FromLong   (params->layer_id);
    case Parameters_PERIMETER_FLOW:      return new_py_Flow(c, &params->perimeter_flow);
    case Parameters_EXT_PERIMETER_FLOW:  return new_py_Flow(c, &params->ext_perimeter_flow);
    case Parameters_OVERHANG_FLOW:       return new_py_Flow(c, &params->overhang_flow);
    case Parameters_SOLID_INFILL_FLOW:   return new_py_Flow(c, &params->solid_infill_flow);
    case Parameters_CFF_PERIMETER_FLOW:  return new_py_Flow(c, &params->cff_perimeter_flow);
    case Parameters_CFF_INFILL_FLOW:     return new_py_Flow(c, &params->cff_infill_flow);
    case Parameters_CONFIG:              return new_py_PrintRegionConfig(c, &params->config);
    case Parameters_OBJECT_CONFIG:       return new_py_PrintObjectConfig(c, &params->object_config);
    case Parameters_PRINT_CONFIG:        return new_py_PrintConfig(c, &params->print_config);
    case Parameters_SPIRAL_VASE:         return c->pyfuncs.PyBool_FromLong   (params->spiral_vase);
    case Parameters_SCALED_RESOLUTION:   return c->pyfuncs.PyFloat_FromDouble(params->scaled_resolution);
    case Parameters_EXT_MM3_PER_MM:      return c->pyfuncs.PyFloat_FromDouble(params->ext_mm3_per_mm);
    case Parameters_MM3_PER_MM:          return c->pyfuncs.PyFloat_FromDouble(params->mm3_per_mm);
    case Parameters_MM3_PER_MM_OVERHANG: return c->pyfuncs.PyFloat_FromDouble(params->mm3_per_mm_overhang);
    }
    return nullptr;
}

static PyGetSetDef py_Parameters_getset[] = {
    { "layer_height",        py_Parameters_get, nullptr, nullptr, EPTR(Parameters_LAYER_HEIGHT) },
    { "layer_id",            py_Parameters_get, nullptr, nullptr, EPTR(Parameters_LAYER_ID) },
    { "perimeter_flow",      py_Parameters_get, nullptr, nullptr, EPTR(Parameters_PERIMETER_FLOW) },
    { "ext_perimeter_flow",  py_Parameters_get, nullptr, nullptr, EPTR(Parameters_EXT_PERIMETER_FLOW) },
    { "overhang_flow",       py_Parameters_get, nullptr, nullptr, EPTR(Parameters_OVERHANG_FLOW) },
    { "solid_infill_flow",   py_Parameters_get, nullptr, nullptr, EPTR(Parameters_SOLID_INFILL_FLOW) },
    { "cff_perimeter_flow",  py_Parameters_get, nullptr, nullptr, EPTR(Parameters_CFF_PERIMETER_FLOW) },
    { "cff_infill_flow",     py_Parameters_get, nullptr, nullptr, EPTR(Parameters_CFF_INFILL_FLOW) },
    { "config",              py_Parameters_get, nullptr, nullptr, EPTR(Parameters_CONFIG) },
    { "object_config",       py_Parameters_get, nullptr, nullptr, EPTR(Parameters_OBJECT_CONFIG) },
    { "print_config",        py_Parameters_get, nullptr, nullptr, EPTR(Parameters_PRINT_CONFIG) },
    { "spiral_vase",         py_Parameters_get, nullptr, nullptr, EPTR(Parameters_SPIRAL_VASE) },
    { "scaled_resolution",   py_Parameters_get, nullptr, nullptr, EPTR(Parameters_SCALED_RESOLUTION) },
    { "ext_mm3_per_mm",      py_Parameters_get, nullptr, nullptr, EPTR(Parameters_EXT_MM3_PER_MM) },
    { "mm3_per_mm",          py_Parameters_get, nullptr, nullptr, EPTR(Parameters_MM3_PER_MM) },
    { "mm3_per_mm_overhang", py_Parameters_get, nullptr, nullptr, EPTR(Parameters_MM3_PER_MM_OVERHANG) },
    { nullptr, nullptr, nullptr, nullptr, nullptr },
};

static PyObject *py_Parameters_repr(PyObject *self)
{
    return py_repr_from_getset(self, py_Parameters_getset, "Parameters");
}

static PyType_Slot py_Parameters_slots[] = {
    { Py_tp_getset, py_Parameters_getset },
    { Py_tp_repr,   (void *) py_Parameters_repr },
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
    py_ctx->PS_FlowType              = pyfuncs->PyType_FromSpec(&py_Flow_getset.m_spec);
    py_ctx->PS_ParametersType        = pyfuncs->PyType_FromSpec(&py_Parameters_spec);
    py_ctx->PS_PrintRegionConfigType = pyfuncs->PyType_FromSpec(&py_PrintRegionConfig_spec);
    py_ctx->PS_PrintObjectConfigType = pyfuncs->PyType_FromSpec(&py_PrintObjectConfig_spec);
    py_ctx->PS_PrintConfigType       = pyfuncs->PyType_FromSpec(&py_PrintConfig_spec);
    py_ctx->PS_PolygonType           = pyfuncs->PyType_FromSpec(&py_Polygon_spec);
    py_ctx->PS_PolygonsType          = pyfuncs->PyType_FromSpec(&py_Polygons_spec);
    py_ctx->PS_ExPolygonType         = pyfuncs->PyType_FromSpec(&py_ExPolygon_spec);
    py_ctx->PS_ExPolygonsType        = pyfuncs->PyType_FromSpec(&py_ExPolygons_spec);
    py_ctx->PS_SurfaceType           = pyfuncs->PyType_FromSpec(&py_Surface_spec);
}

/*********************************************************************/
FFPythonObject *ff_python_create_dict(FFPythonContext *py_ctx)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    PyObject *dict = pyfuncs->PyDict_New();
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) dict;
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

/*********************************************************************/
FFPythonObject *ff_python_wrap_Surface(FFPythonContext *py_ctx, const Surface *surface)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
    pyfuncs->PyObject_Init((PyObject *) obj, py_ctx->PS_SurfaceType);
    obj->py_ctx = py_ctx;
    obj->ptr = surface;
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) obj;
}

/*********************************************************************/
FFPythonObject *ff_python_wrap_ExPolygons(FFPythonContext *py_ctx, const ExPolygons *expolygons)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    PyObject *obj = expolygons == nullptr ? Py_None_New(py_ctx) : new_py_ExPolygons(py_ctx, expolygons);
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) obj;
}
