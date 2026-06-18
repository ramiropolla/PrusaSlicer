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

#include <cmath>
#include <cstring>
#include <string>

#include <boost/log/trivial.hpp>

#include "ExtrusionEntityCollection.hpp"
#include "PerimeterGenerator.hpp"
#include "PythonPrusaInterface.hpp"
#include "PythonScript.hpp"

using namespace Slic3r;

#define USE_WKB_FOR_SHAPELY

/*********************************************************************/
typedef struct {
    PyObject ob_base;
    FFPythonContext *py_ctx;
    const void *ptr;
    const char *type_name;
    PyGetSetDef *getset;
} py_wrapper;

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
static PyObject *py_scalar_to_PyObject(PythonFunctions *pyfuncs, float val)
{
    return pyfuncs->PyFloat_FromDouble(val);
}
static PyObject *py_scalar_to_PyObject(PythonFunctions *pyfuncs, double val)
{
    return pyfuncs->PyFloat_FromDouble(val);
}
static PyObject *py_scalar_to_PyObject(PythonFunctions *pyfuncs, int val)
{
    return pyfuncs->PyLong_FromLong(val);
}
static PyObject *py_scalar_to_PyObject(PythonFunctions *pyfuncs, bool val)
{
    return pyfuncs->PyBool_FromLong(val);
}
static PyObject *py_scalar_to_PyObject(PythonFunctions *pyfuncs, unsigned char val)
{
    return pyfuncs->PyBool_FromLong(val);
}
static PyObject *py_scalar_to_PyObject(PythonFunctions *pyfuncs, const char *val)
{
    return pyfuncs->PyUnicode_FromString(val);
}
static PyObject *py_scalar_to_PyObject(PythonFunctions *pyfuncs, const std::string &val)
{
    return pyfuncs->PyUnicode_FromString(val.c_str());
}

template <typename T, typename RT>
struct py_get_field {
    using getter_fn = RT (*)(const T *self);
    const char *name;
    getter_fn func;

    static PyObject *py_get_fn(PyObject *self, void *closure)
    {
        py_wrapper *_self = (py_wrapper *) self;
        FFPythonContext *py_ctx = _self->py_ctx;
        PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
        getter_fn func = (getter_fn) closure;
        const T *obj = (const T *) _self->ptr;
        RT val = func(obj);
        return py_scalar_to_PyObject(pyfuncs, val);
    }
};

template <typename T>
struct py_get_field<T, PyObject *> {
    using getter_fn = PyObject *(*)(const T *self, FFPythonContext *py_ctx);
    const char *name;
    getter_fn func;

    static PyObject *py_get_fn(PyObject *self, void *closure)
    {
        py_wrapper *_self = (py_wrapper *) self;
        FFPythonContext *py_ctx = _self->py_ctx;
        getter_fn func = (getter_fn) closure;
        const T *obj = (const T *) _self->ptr;
        return func(obj, py_ctx);
    }
};

template <typename T, typename ElemT>
struct py_get_field<T, const std::vector<ElemT>*> {
    using getter_fn = const std::vector<ElemT>* (*)(const T *self);
    const char *name;
    getter_fn func;

    static PyObject *py_get_fn(PyObject *self, void *closure)
    {
        py_wrapper *_self = (py_wrapper *) self;
        FFPythonContext *py_ctx = _self->py_ctx;
        PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
        getter_fn func = (getter_fn) closure;
        const T *obj = (const T *) _self->ptr;
        const std::vector<ElemT> *vec = func(obj);
        PyObject *list = pyfuncs->PyList_New(vec->size());
        for (size_t i = 0; i < vec->size(); i++)
            pyfuncs->PyList_SetItem(list, i, py_scalar_to_PyObject(pyfuncs, (*vec)[i]));
        return list;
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

    PyObject *py_new(FFPythonContext *py_ctx, PyObject *type, const T *self)
    {
        PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
        py_wrapper *obj = (py_wrapper *) pyfuncs->PyObject_Malloc(sizeof(py_wrapper));
        pyfuncs->PyObject_Init((PyObject *) obj, type);
        obj->py_ctx = py_ctx;
        obj->ptr = self;
        obj->type_name = m_spec.name;
        obj->getset = m_getset;
        return (PyObject *) obj;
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
            BOOST_LOG_TRIVIAL(error) << "PythonPrusaInterface: Number of fields in " << m_spec.name << " should be " << i << " and not " << N << ".\n";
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
static PyObject *new_py_Flow(FFPythonContext *py_ctx, const Flow *obj);
static PyObject *new_py_PrintRegionConfig(FFPythonContext *py_ctx, const PrintRegionConfig *obj);
static PyObject *new_py_PrintObjectConfig(FFPythonContext *py_ctx, const PrintObjectConfig *obj);
static PyObject *new_py_PrintConfig(FFPythonContext *py_ctx, const PrintConfig *obj);
static PyObject *expolygon_to_shapely(FFPythonContext *py_ctx, const ExPolygon &ep);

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

static PyObject *new_py_Flow(FFPythonContext *py_ctx, const Flow *obj)
{
    return py_Flow_getset.py_new(py_ctx, py_ctx->PS_FlowType, obj);
}

/*********************************************************************/
static py_getset<PrintRegionConfig, 76> py_PrintRegionConfig_getset = {
    "PrintRegionConfig",
    py_get_field<PrintRegionConfig, bool>   { "automatic_infill_combination",                  [](auto *self) { return self->automatic_infill_combination.value; } },
    py_get_field<PrintRegionConfig, double> { "automatic_infill_combination_max_layer_height", [](auto *self) { return self->automatic_infill_combination_max_layer_height.value; } },
    py_get_field<PrintRegionConfig, double> { "bridge_angle",                                  [](auto *self) { return self->bridge_angle.value; } },
    py_get_field<PrintRegionConfig, int>    { "bottom_solid_layers",                           [](auto *self) { return self->bottom_solid_layers.value; } },
    py_get_field<PrintRegionConfig, double> { "bottom_solid_min_thickness",                    [](auto *self) { return self->bottom_solid_min_thickness.value; } },
    py_get_field<PrintRegionConfig, double> { "bridge_flow_ratio",                             [](auto *self) { return self->bridge_flow_ratio.value; } },
    py_get_field<PrintRegionConfig, double> { "bridge_speed",                                  [](auto *self) { return self->bridge_speed.value; } },
    py_get_field<PrintRegionConfig, int>    { "ensure_vertical_shell_thickness",               [](auto *self) { return (int) self->ensure_vertical_shell_thickness.value; } },
    py_get_field<PrintRegionConfig, double> { "over_bridge_speed",                             [](auto *self) { return self->over_bridge_speed.value; } },
    py_get_field<PrintRegionConfig, int>    { "top_fill_pattern",                              [](auto *self) { return (int) self->top_fill_pattern.value; } },
    py_get_field<PrintRegionConfig, int>    { "bottom_fill_pattern",                           [](auto *self) { return (int) self->bottom_fill_pattern.value; } },
    py_get_field<PrintRegionConfig, double> { "external_perimeter_extrusion_width",            [](auto *self) { return self->external_perimeter_extrusion_width.value; } },
    py_get_field<PrintRegionConfig, double> { "external_perimeter_speed",                      [](auto *self) { return self->external_perimeter_speed.value; } },
    py_get_field<PrintRegionConfig, bool>   { "enable_dynamic_overhang_speeds",                [](auto *self) { return self->enable_dynamic_overhang_speeds.value; } },
    py_get_field<PrintRegionConfig, double> { "overhang_speed_0",                              [](auto *self) { return self->overhang_speed_0.value; } },
    py_get_field<PrintRegionConfig, double> { "overhang_speed_1",                              [](auto *self) { return self->overhang_speed_1.value; } },
    py_get_field<PrintRegionConfig, double> { "overhang_speed_2",                              [](auto *self) { return self->overhang_speed_2.value; } },
    py_get_field<PrintRegionConfig, double> { "overhang_speed_3",                              [](auto *self) { return self->overhang_speed_3.value; } },
    py_get_field<PrintRegionConfig, bool>   { "external_perimeters_first",                     [](auto *self) { return self->external_perimeters_first.value; } },
    py_get_field<PrintRegionConfig, bool>   { "extra_perimeters",                              [](auto *self) { return self->extra_perimeters.value; } },
    py_get_field<PrintRegionConfig, bool>   { "extra_perimeters_on_overhangs",                 [](auto *self) { return self->extra_perimeters_on_overhangs.value; } },
    py_get_field<PrintRegionConfig, double> { "fill_angle",                                    [](auto *self) { return self->fill_angle.value; } },
    py_get_field<PrintRegionConfig, double> { "fill_density",                                  [](auto *self) { return self->fill_density.value; } },
    py_get_field<PrintRegionConfig, int>    { "fill_pattern",                                  [](auto *self) { return (int) self->fill_pattern.value; } },
    py_get_field<PrintRegionConfig, int>    { "fuzzy_skin",                                    [](auto *self) { return (int) self->fuzzy_skin.value; } },
    py_get_field<PrintRegionConfig, double> { "fuzzy_skin_thickness",                          [](auto *self) { return self->fuzzy_skin_thickness.value; } },
    py_get_field<PrintRegionConfig, double> { "fuzzy_skin_point_dist",                         [](auto *self) { return self->fuzzy_skin_point_dist.value; } },
    py_get_field<PrintRegionConfig, bool>   { "gap_fill_enabled",                              [](auto *self) { return self->gap_fill_enabled.value; } },
    py_get_field<PrintRegionConfig, double> { "gap_fill_speed",                                [](auto *self) { return self->gap_fill_speed.value; } },
    py_get_field<PrintRegionConfig, double> { "infill_anchor",                                 [](auto *self) { return self->infill_anchor.value; } },
    py_get_field<PrintRegionConfig, double> { "infill_anchor_max",                             [](auto *self) { return self->infill_anchor_max.value; } },
    py_get_field<PrintRegionConfig, int>    { "infill_extruder",                               [](auto *self) { return self->infill_extruder.value; } },
    py_get_field<PrintRegionConfig, double> { "infill_extrusion_width",                        [](auto *self) { return self->infill_extrusion_width.value; } },
    py_get_field<PrintRegionConfig, int>    { "infill_every_layers",                           [](auto *self) { return self->infill_every_layers.value; } },
    py_get_field<PrintRegionConfig, double> { "infill_overlap",                                [](auto *self) { return self->infill_overlap.value; } },
    py_get_field<PrintRegionConfig, double> { "infill_speed",                                  [](auto *self) { return self->infill_speed.value; } },
    py_get_field<PrintRegionConfig, bool>   { "ironing",                                       [](auto *self) { return self->ironing.value; } },
    py_get_field<PrintRegionConfig, int>    { "ironing_type",                                  [](auto *self) { return (int) self->ironing_type.value; } },
    py_get_field<PrintRegionConfig, double> { "ironing_flowrate",                              [](auto *self) { return self->ironing_flowrate.value; } },
    py_get_field<PrintRegionConfig, double> { "ironing_spacing",                               [](auto *self) { return self->ironing_spacing.value; } },
    py_get_field<PrintRegionConfig, double> { "ironing_speed",                                 [](auto *self) { return self->ironing_speed.value; } },
    py_get_field<PrintRegionConfig, bool>   { "overhangs",                                     [](auto *self) { return self->overhangs.value; } },
    py_get_field<PrintRegionConfig, int>    { "perimeter_extruder",                            [](auto *self) { return self->perimeter_extruder.value; } },
    py_get_field<PrintRegionConfig, double> { "perimeter_extrusion_width",                     [](auto *self) { return self->perimeter_extrusion_width.value; } },
    py_get_field<PrintRegionConfig, double> { "perimeter_speed",                               [](auto *self) { return self->perimeter_speed.value; } },
    py_get_field<PrintRegionConfig, int>    { "perimeters",                                    [](auto *self) { return self->perimeters.value; } },
    py_get_field<PrintRegionConfig, double> { "small_perimeter_speed",                         [](auto *self) { return self->small_perimeter_speed.value; } },
    py_get_field<PrintRegionConfig, double> { "solid_infill_below_area",                       [](auto *self) { return self->solid_infill_below_area.value; } },
    py_get_field<PrintRegionConfig, int>    { "solid_infill_extruder",                         [](auto *self) { return self->solid_infill_extruder.value; } },
    py_get_field<PrintRegionConfig, double> { "solid_infill_extrusion_width",                  [](auto *self) { return self->solid_infill_extrusion_width.value; } },
    py_get_field<PrintRegionConfig, int>    { "solid_infill_every_layers",                     [](auto *self) { return self->solid_infill_every_layers.value; } },
    py_get_field<PrintRegionConfig, double> { "solid_infill_speed",                            [](auto *self) { return self->solid_infill_speed.value; } },
    py_get_field<PrintRegionConfig, bool>   { "thin_walls",                                    [](auto *self) { return self->thin_walls.value; } },
    py_get_field<PrintRegionConfig, double> { "top_infill_extrusion_width",                    [](auto *self) { return self->top_infill_extrusion_width.value; } },
    py_get_field<PrintRegionConfig, int>    { "top_solid_layers",                              [](auto *self) { return self->top_solid_layers.value; } },
    py_get_field<PrintRegionConfig, double> { "top_solid_min_thickness",                       [](auto *self) { return self->top_solid_min_thickness.value; } },
    py_get_field<PrintRegionConfig, double> { "top_solid_infill_speed",                        [](auto *self) { return self->top_solid_infill_speed.value; } },
    py_get_field<PrintRegionConfig, bool>   { "wipe_into_infill",                              [](auto *self) { return self->wipe_into_infill.value; } },
    py_get_field<PrintRegionConfig, int>    { "top_one_perimeter_type",                        [](auto *self) { return (int) self->top_one_perimeter_type.value; } },
    py_get_field<PrintRegionConfig, bool>   { "only_one_perimeter_first_layer",                [](auto *self) { return self->only_one_perimeter_first_layer.value; } },
    py_get_field<PrintRegionConfig, int>    { "scarf_seam_placement",                          [](auto *self) { return (int) self->scarf_seam_placement.value; } },
    py_get_field<PrintRegionConfig, bool>   { "scarf_seam_only_on_smooth",                     [](auto *self) { return self->scarf_seam_only_on_smooth.value; } },
    py_get_field<PrintRegionConfig, double> { "scarf_seam_start_height",                       [](auto *self) { return self->scarf_seam_start_height.value; } },
    py_get_field<PrintRegionConfig, bool>   { "scarf_seam_entire_loop",                        [](auto *self) { return self->scarf_seam_entire_loop.value; } },
    py_get_field<PrintRegionConfig, double> { "scarf_seam_length",                             [](auto *self) { return self->scarf_seam_length.value; } },
    py_get_field<PrintRegionConfig, double> { "scarf_seam_max_segment_length",                 [](auto *self) { return self->scarf_seam_max_segment_length.value; } },
    py_get_field<PrintRegionConfig, bool>   { "scarf_seam_on_inner_perimeters",                [](auto *self) { return self->scarf_seam_on_inner_perimeters.value; } },
    py_get_field<PrintRegionConfig, int>    { "cff_extruder",                                  [](auto *self) { return self->cff_extruder.value; } },
    py_get_field<PrintRegionConfig, bool>   { "cff_disable_retraction",                        [](auto *self) { return self->cff_disable_retraction.value; } },
    py_get_field<PrintRegionConfig, int>    { "cff_perimeters",                                [](auto *self) { return self->cff_perimeters.value; } },
    py_get_field<PrintRegionConfig, int>    { "innermost_perimeters",                          [](auto *self) { return self->innermost_perimeters.value; } },
    py_get_field<PrintRegionConfig, double> { "cff_perimeter_speed",                           [](auto *self) { return self->cff_perimeter_speed.value; } },
    py_get_field<PrintRegionConfig, double> { "cff_perimeter_extrusion_width",                 [](auto *self) { return self->cff_perimeter_extrusion_width.value; } },
    py_get_field<PrintRegionConfig, bool>   { "cff_infill",                                    [](auto *self) { return self->cff_infill.value; } },
    py_get_field<PrintRegionConfig, double> { "cff_infill_speed",                              [](auto *self) { return self->cff_infill_speed.value; } },
    py_get_field<PrintRegionConfig, double> { "cff_infill_extrusion_width",                    [](auto *self) { return self->cff_infill_extrusion_width.value; } },
};

static PyObject *new_py_PrintRegionConfig(FFPythonContext *py_ctx, const PrintRegionConfig *obj)
{
    return py_PrintRegionConfig_getset.py_new(py_ctx, py_ctx->PS_PrintRegionConfigType, obj);
}

/*********************************************************************/
static py_getset<PrintObjectConfig, 70> py_PrintObjectConfig_getset = {
    "PrintObjectConfig",
    py_get_field<PrintObjectConfig, double> { "brim_separation",                          [](auto *self) { return self->brim_separation.value; } },
    py_get_field<PrintObjectConfig, int>    { "brim_type",                                [](auto *self) { return (int) self->brim_type.value; } },
    py_get_field<PrintObjectConfig, double> { "brim_width",                               [](auto *self) { return self->brim_width.value; } },
    py_get_field<PrintObjectConfig, bool>   { "dont_support_bridges",                     [](auto *self) { return self->dont_support_bridges.value; } },
    py_get_field<PrintObjectConfig, double> { "elefant_foot_compensation",                [](auto *self) { return self->elefant_foot_compensation.value; } },
    py_get_field<PrintObjectConfig, double> { "extrusion_width",                          [](auto *self) { return self->extrusion_width.value; } },
    py_get_field<PrintObjectConfig, double> { "first_layer_acceleration_over_raft",       [](auto *self) { return self->first_layer_acceleration_over_raft.value; } },
    py_get_field<PrintObjectConfig, double> { "first_layer_speed_over_raft",              [](auto *self) { return self->first_layer_speed_over_raft.value; } },
    py_get_field<PrintObjectConfig, bool>   { "interface_shells",                         [](auto *self) { return self->interface_shells.value; } },
    py_get_field<PrintObjectConfig, double> { "layer_height",                             [](auto *self) { return self->layer_height.value; } },
    py_get_field<PrintObjectConfig, double> { "mmu_segmented_region_max_width",           [](auto *self) { return self->mmu_segmented_region_max_width.value; } },
    py_get_field<PrintObjectConfig, double> { "mmu_segmented_region_interlocking_depth",  [](auto *self) { return self->mmu_segmented_region_interlocking_depth.value; } },
    py_get_field<PrintObjectConfig, double> { "raft_contact_distance",                    [](auto *self) { return self->raft_contact_distance.value; } },
    py_get_field<PrintObjectConfig, double> { "raft_expansion",                           [](auto *self) { return self->raft_expansion.value; } },
    py_get_field<PrintObjectConfig, double> { "raft_first_layer_density",                 [](auto *self) { return self->raft_first_layer_density.value; } },
    py_get_field<PrintObjectConfig, double> { "raft_first_layer_expansion",               [](auto *self) { return self->raft_first_layer_expansion.value; } },
    py_get_field<PrintObjectConfig, int>    { "raft_layers",                              [](auto *self) { return self->raft_layers.value; } },
    py_get_field<PrintObjectConfig, int>    { "seam_position",                            [](auto *self) { return (int) self->seam_position.value; } },
    py_get_field<PrintObjectConfig, bool>   { "staggered_inner_seams",                    [](auto *self) { return self->staggered_inner_seams.value; } },
    py_get_field<PrintObjectConfig, double> { "slice_closing_radius",                     [](auto *self) { return self->slice_closing_radius.value; } },
    py_get_field<PrintObjectConfig, int>    { "slicing_mode",                             [](auto *self) { return (int) self->slicing_mode.value; } },
    py_get_field<PrintObjectConfig, int>    { "perimeter_generator",                      [](auto *self) { return (int) self->perimeter_generator.value; } },
    py_get_field<PrintObjectConfig, double> { "wall_transition_length",                   [](auto *self) { return self->wall_transition_length.value; } },
    py_get_field<PrintObjectConfig, double> { "wall_transition_filter_deviation",         [](auto *self) { return self->wall_transition_filter_deviation.value; } },
    py_get_field<PrintObjectConfig, double> { "wall_transition_angle",                    [](auto *self) { return self->wall_transition_angle.value; } },
    py_get_field<PrintObjectConfig, int>    { "wall_distribution_count",                  [](auto *self) { return self->wall_distribution_count.value; } },
    py_get_field<PrintObjectConfig, double> { "min_feature_size",                         [](auto *self) { return self->min_feature_size.value; } },
    py_get_field<PrintObjectConfig, double> { "min_bead_width",                           [](auto *self) { return self->min_bead_width.value; } },
    py_get_field<PrintObjectConfig, bool>   { "support_material",                         [](auto *self) { return self->support_material.value; } },
    py_get_field<PrintObjectConfig, bool>   { "support_material_auto",                    [](auto *self) { return self->support_material_auto.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_angle",                   [](auto *self) { return self->support_material_angle.value; } },
    py_get_field<PrintObjectConfig, bool>   { "support_material_buildplate_only",         [](auto *self) { return self->support_material_buildplate_only.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_contact_distance",        [](auto *self) { return self->support_material_contact_distance.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_bottom_contact_distance", [](auto *self) { return self->support_material_bottom_contact_distance.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_enforce_layers",          [](auto *self) { return self->support_material_enforce_layers.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_extruder",                [](auto *self) { return self->support_material_extruder.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_extrusion_width",         [](auto *self) { return self->support_material_extrusion_width.value; } },
    py_get_field<PrintObjectConfig, bool>   { "support_material_interface_contact_loops", [](auto *self) { return self->support_material_interface_contact_loops.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_interface_extruder",      [](auto *self) { return self->support_material_interface_extruder.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_interface_layers",        [](auto *self) { return self->support_material_interface_layers.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_bottom_interface_layers", [](auto *self) { return self->support_material_bottom_interface_layers.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_interface_spacing",       [](auto *self) { return self->support_material_interface_spacing.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_interface_speed",         [](auto *self) { return self->support_material_interface_speed.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_pattern",                 [](auto *self) { return (int) self->support_material_pattern.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_interface_pattern",       [](auto *self) { return (int) self->support_material_interface_pattern.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_closing_radius",          [](auto *self) { return self->support_material_closing_radius.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_spacing",                 [](auto *self) { return self->support_material_spacing.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_speed",                   [](auto *self) { return self->support_material_speed.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_style",                   [](auto *self) { return (int) self->support_material_style.value; } },
    py_get_field<PrintObjectConfig, bool>   { "support_material_synchronize_layers",      [](auto *self) { return self->support_material_synchronize_layers.value; } },
    py_get_field<PrintObjectConfig, int>    { "support_material_threshold",               [](auto *self) { return self->support_material_threshold.value; } },
    py_get_field<PrintObjectConfig, bool>   { "support_material_with_sheath",             [](auto *self) { return self->support_material_with_sheath.value; } },
    py_get_field<PrintObjectConfig, double> { "support_material_xy_spacing",              [](auto *self) { return self->support_material_xy_spacing.value; } },
    py_get_field<PrintObjectConfig, double> { "support_tree_angle",                       [](auto *self) { return self->support_tree_angle.value; } },
    py_get_field<PrintObjectConfig, double> { "support_tree_angle_slow",                  [](auto *self) { return self->support_tree_angle_slow.value; } },
    py_get_field<PrintObjectConfig, double> { "support_tree_branch_diameter",             [](auto *self) { return self->support_tree_branch_diameter.value; } },
    py_get_field<PrintObjectConfig, double> { "support_tree_branch_diameter_angle",       [](auto *self) { return self->support_tree_branch_diameter_angle.value; } },
    py_get_field<PrintObjectConfig, double> { "support_tree_branch_diameter_double_wall", [](auto *self) { return self->support_tree_branch_diameter_double_wall.value; } },
    py_get_field<PrintObjectConfig, double> { "support_tree_top_rate",                    [](auto *self) { return self->support_tree_top_rate.value; } },
    py_get_field<PrintObjectConfig, double> { "support_tree_branch_distance",             [](auto *self) { return self->support_tree_branch_distance.value; } },
    py_get_field<PrintObjectConfig, double> { "support_tree_tip_diameter",                [](auto *self) { return self->support_tree_tip_diameter.value; } },
    py_get_field<PrintObjectConfig, bool>   { "thick_bridges",                            [](auto *self) { return self->thick_bridges.value; } },
    py_get_field<PrintObjectConfig, double> { "xy_size_compensation",                     [](auto *self) { return self->xy_size_compensation.value; } },
    py_get_field<PrintObjectConfig, bool>   { "wipe_into_objects",                        [](auto *self) { return self->wipe_into_objects.value; } },
    py_get_field<PrintObjectConfig, bool>   { "interlocking_beam",                        [](auto *self) { return self->interlocking_beam.value; } },
    py_get_field<PrintObjectConfig, double> { "interlocking_beam_width",                  [](auto *self) { return self->interlocking_beam_width.value; } },
    py_get_field<PrintObjectConfig, double> { "interlocking_orientation",                 [](auto *self) { return self->interlocking_orientation.value; } },
    py_get_field<PrintObjectConfig, int>    { "interlocking_beam_layer_count",            [](auto *self) { return self->interlocking_beam_layer_count.value; } },
    py_get_field<PrintObjectConfig, int>    { "interlocking_depth",                       [](auto *self) { return self->interlocking_depth.value; } },
    py_get_field<PrintObjectConfig, int>    { "interlocking_boundary_avoidance",          [](auto *self) { return self->interlocking_boundary_avoidance.value; } },
};

static PyObject *new_py_PrintObjectConfig(FFPythonContext *py_ctx, const PrintObjectConfig *obj)
{
    return py_PrintObjectConfig_getset.py_new(py_ctx, py_ctx->PS_PrintObjectConfigType, obj);
}

/*********************************************************************/
// PrintConfig fields: scalars, strings, and arrays (ConfigOptionFloats/Ints/Bools/Strings).
// Skipped: ConfigOptionPoints, ConfigOptionEnums (array), ConfigOptionPercents,
//          ConfigOptionFloatsOrPercents, ConfigOptionIntsNullable.
// Order: GCodeConfig fields first, then PrintConfig's own fields (declaration order).
static py_getset<PrintConfig, 186> py_PrintConfig_getset = {
    "PrintConfig",
    // GCodeConfig
    py_get_field<PrintConfig, int>                               { "arc_fitting",                                  [](auto *self) { return (int) self->arc_fitting.value; } },
    py_get_field<PrintConfig, bool>                              { "autoemit_temperature_commands",                [](auto *self) { return self->autoemit_temperature_commands.value; } },
    py_get_field<PrintConfig, int>                               { "bed_temperature_extruder",                     [](auto *self) { return self->bed_temperature_extruder.value; } },
    py_get_field<PrintConfig, const char*>                       { "before_layer_gcode",                           [](auto *self) { return self->before_layer_gcode.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "between_objects_gcode",                        [](auto *self) { return self->between_objects_gcode.value.c_str(); } },
    py_get_field<PrintConfig, bool>                              { "binary_gcode",                                 [](auto *self) { return self->binary_gcode.value; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "deretract_speed",                              [](auto *self) { return &self->deretract_speed.values; } },
    py_get_field<PrintConfig, const char*>                       { "end_gcode",                                    [](auto *self) { return self->end_gcode.value.c_str(); } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "end_filament_gcode",                           [](auto *self) { return &self->end_filament_gcode.values; } },
    py_get_field<PrintConfig, const char*>                       { "extrusion_axis",                               [](auto *self) { return self->extrusion_axis.value.c_str(); } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "extrusion_multiplier",                         [](auto *self) { return &self->extrusion_multiplier.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_diameter",                            [](auto *self) { return &self->filament_diameter.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_density",                             [](auto *self) { return &self->filament_density.values; } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "filament_type",                                [](auto *self) { return &self->filament_type.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "filament_soluble",                             [](auto *self) { return &self->filament_soluble.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "filament_abrasive",                            [](auto *self) { return &self->filament_abrasive.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_cost",                                [](auto *self) { return &self->filament_cost.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_spool_weight",                        [](auto *self) { return &self->filament_spool_weight.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_max_volumetric_speed",                [](auto *self) { return &self->filament_max_volumetric_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_infill_max_speed",                    [](auto *self) { return &self->filament_infill_max_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_infill_max_crossing_speed",           [](auto *self) { return &self->filament_infill_max_crossing_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_loading_speed",                       [](auto *self) { return &self->filament_loading_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_loading_speed_start",                 [](auto *self) { return &self->filament_loading_speed_start.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_load_time",                           [](auto *self) { return &self->filament_load_time.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_unloading_speed",                     [](auto *self) { return &self->filament_unloading_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_unloading_speed_start",               [](auto *self) { return &self->filament_unloading_speed_start.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_toolchange_delay",                    [](auto *self) { return &self->filament_toolchange_delay.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_unload_time",                         [](auto *self) { return &self->filament_unload_time.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "filament_cooling_moves",                       [](auto *self) { return &self->filament_cooling_moves.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_cooling_initial_speed",               [](auto *self) { return &self->filament_cooling_initial_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_minimal_purge_on_wipe_tower",         [](auto *self) { return &self->filament_minimal_purge_on_wipe_tower.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_cooling_final_speed",                 [](auto *self) { return &self->filament_cooling_final_speed.values; } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "filament_ramming_parameters",                  [](auto *self) { return &self->filament_ramming_parameters.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "filament_multitool_ramming",                   [](auto *self) { return &self->filament_multitool_ramming.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_multitool_ramming_volume",            [](auto *self) { return &self->filament_multitool_ramming_volume.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_multitool_ramming_flow",              [](auto *self) { return &self->filament_multitool_ramming_flow.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_stamping_loading_speed",              [](auto *self) { return &self->filament_stamping_loading_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "filament_stamping_distance",                   [](auto *self) { return &self->filament_stamping_distance.values; } },
    py_get_field<PrintConfig, bool>                              { "gcode_deterministic",                          [](auto *self) { return self->gcode_deterministic.value; } },
    py_get_field<PrintConfig, bool>                              { "gcode_annotations",                            [](auto *self) { return self->gcode_annotations.value; } },
    py_get_field<PrintConfig, bool>                              { "gcode_comments",                               [](auto *self) { return self->gcode_comments.value; } },
    py_get_field<PrintConfig, int>                               { "gcode_flavor",                                 [](auto *self) { return (int) self->gcode_flavor.value; } },
    py_get_field<PrintConfig, int>                               { "gcode_label_objects",                          [](auto *self) { return (int) self->gcode_label_objects.value; } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "gcode_substitutions",                          [](auto *self) { return &self->gcode_substitutions.values; } },
    py_get_field<PrintConfig, const char*>                       { "layer_gcode",                                  [](auto *self) { return self->layer_gcode.value.c_str(); } },
    py_get_field<PrintConfig, double>                            { "max_print_speed",                              [](auto *self) { return self->max_print_speed.value; } },
    py_get_field<PrintConfig, double>                            { "max_volumetric_speed",                         [](auto *self) { return self->max_volumetric_speed.value; } },
    py_get_field<PrintConfig, double>                            { "max_volumetric_extrusion_rate_slope_positive", [](auto *self) { return self->max_volumetric_extrusion_rate_slope_positive.value; } },
    py_get_field<PrintConfig, double>                            { "max_volumetric_extrusion_rate_slope_negative", [](auto *self) { return self->max_volumetric_extrusion_rate_slope_negative.value; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "travel_ramping_lift",                          [](auto *self) { return &self->travel_ramping_lift.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "travel_max_lift",                              [](auto *self) { return &self->travel_max_lift.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "travel_slope",                                 [](auto *self) { return &self->travel_slope.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "travel_lift_before_obstacle",                  [](auto *self) { return &self->travel_lift_before_obstacle.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "nozzle_high_flow",                             [](auto *self) { return &self->nozzle_high_flow.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_length",                               [](auto *self) { return &self->retract_length.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_length_toolchange",                    [](auto *self) { return &self->retract_length_toolchange.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_lift",                                 [](auto *self) { return &self->retract_lift.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_lift_above",                           [](auto *self) { return &self->retract_lift_above.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_lift_below",                           [](auto *self) { return &self->retract_lift_below.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_restart_extra",                        [](auto *self) { return &self->retract_restart_extra.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_restart_extra_toolchange",             [](auto *self) { return &self->retract_restart_extra_toolchange.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_speed",                                [](auto *self) { return &self->retract_speed.values; } },
    py_get_field<PrintConfig, double>                            { "seam_gap_distance",                            [](auto *self) { return self->seam_gap_distance.value; } },
    py_get_field<PrintConfig, const char*>                       { "custom_parameters_printer",                    [](auto *self) { return self->custom_parameters_printer.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "start_gcode",                                  [](auto *self) { return self->start_gcode.value.c_str(); } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "start_filament_gcode",                         [](auto *self) { return &self->start_filament_gcode.values; } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "custom_parameters_filament",                   [](auto *self) { return &self->custom_parameters_filament.values; } },
    py_get_field<PrintConfig, bool>                              { "single_extruder_multi_material",               [](auto *self) { return self->single_extruder_multi_material.value; } },
    py_get_field<PrintConfig, bool>                              { "single_extruder_multi_material_priming",       [](auto *self) { return self->single_extruder_multi_material_priming.value; } },
    py_get_field<PrintConfig, bool>                              { "wipe_tower_no_sparse_layers",                  [](auto *self) { return self->wipe_tower_no_sparse_layers.value; } },
    py_get_field<PrintConfig, const char*>                       { "toolchange_gcode",                             [](auto *self) { return self->toolchange_gcode.value.c_str(); } },
    py_get_field<PrintConfig, double>                            { "travel_speed",                                 [](auto *self) { return self->travel_speed.value; } },
    py_get_field<PrintConfig, double>                            { "travel_speed_z",                               [](auto *self) { return self->travel_speed_z.value; } },
    py_get_field<PrintConfig, bool>                              { "use_firmware_retraction",                      [](auto *self) { return self->use_firmware_retraction.value; } },
    py_get_field<PrintConfig, bool>                              { "use_relative_e_distances",                     [](auto *self) { return self->use_relative_e_distances.value; } },
    py_get_field<PrintConfig, bool>                              { "use_volumetric_e",                             [](auto *self) { return self->use_volumetric_e.value; } },
    py_get_field<PrintConfig, bool>                              { "variable_layer_height",                        [](auto *self) { return self->variable_layer_height.value; } },
    py_get_field<PrintConfig, double>                            { "cooling_tube_retraction",                      [](auto *self) { return self->cooling_tube_retraction.value; } },
    py_get_field<PrintConfig, double>                            { "cooling_tube_length",                          [](auto *self) { return self->cooling_tube_length.value; } },
    py_get_field<PrintConfig, bool>                              { "high_current_on_filament_swap",                [](auto *self) { return self->high_current_on_filament_swap.value; } },
    py_get_field<PrintConfig, double>                            { "parking_pos_retraction",                       [](auto *self) { return self->parking_pos_retraction.value; } },
    py_get_field<PrintConfig, bool>                              { "remaining_times",                              [](auto *self) { return self->remaining_times.value; } },
    py_get_field<PrintConfig, bool>                              { "silent_mode",                                  [](auto *self) { return self->silent_mode.value; } },
    py_get_field<PrintConfig, double>                            { "extra_loading_move",                           [](auto *self) { return self->extra_loading_move.value; } },
    py_get_field<PrintConfig, double>                            { "multimaterial_purging",                        [](auto *self) { return self->multimaterial_purging.value; } },
    py_get_field<PrintConfig, const char*>                       { "color_change_gcode",                           [](auto *self) { return self->color_change_gcode.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "pause_print_gcode",                            [](auto *self) { return self->pause_print_gcode.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "template_custom_gcode",                        [](auto *self) { return self->template_custom_gcode.value.c_str(); } },
    // PrintConfig own fields
    py_get_field<PrintConfig, bool>                              { "automatic_extrusion_widths",                   [](auto *self) { return self->automatic_extrusion_widths.value; } },
    py_get_field<PrintConfig, bool>                              { "avoid_crossing_curled_overhangs",              [](auto *self) { return self->avoid_crossing_curled_overhangs.value; } },
    py_get_field<PrintConfig, bool>                              { "avoid_crossing_perimeters",                    [](auto *self) { return self->avoid_crossing_perimeters.value; } },
    py_get_field<PrintConfig, double>                            { "avoid_crossing_perimeters_max_detour",         [](auto *self) { return self->avoid_crossing_perimeters_max_detour.value; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "bed_temperature",                              [](auto *self) { return &self->bed_temperature.values; } },
    py_get_field<PrintConfig, double>                            { "bridge_acceleration",                          [](auto *self) { return self->bridge_acceleration.value; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "bridge_fan_speed",                             [](auto *self) { return &self->bridge_fan_speed.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "enable_dynamic_fan_speeds",                    [](auto *self) { return &self->enable_dynamic_fan_speeds.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "overhang_fan_speed_0",                         [](auto *self) { return &self->overhang_fan_speed_0.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "overhang_fan_speed_1",                         [](auto *self) { return &self->overhang_fan_speed_1.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "overhang_fan_speed_2",                         [](auto *self) { return &self->overhang_fan_speed_2.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "overhang_fan_speed_3",                         [](auto *self) { return &self->overhang_fan_speed_3.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "chamber_temperature",                          [](auto *self) { return &self->chamber_temperature.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "chamber_minimal_temperature",                  [](auto *self) { return &self->chamber_minimal_temperature.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "layer_temperature",                            [](auto *self) { return &self->layer_temperature.values; } },
    py_get_field<PrintConfig, bool>                              { "complete_objects",                             [](auto *self) { return self->complete_objects.value; } },
    py_get_field<PrintConfig, bool>                              { "consistent_direction",                         [](auto *self) { return self->consistent_direction.value; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "colorprint_heights",                           [](auto *self) { return &self->colorprint_heights.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "cooling",                                      [](auto *self) { return &self->cooling.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "cooling_perimeter_transition_distance",        [](auto *self) { return &self->cooling_perimeter_transition_distance.values; } },
    py_get_field<PrintConfig, double>                            { "default_acceleration",                         [](auto *self) { return self->default_acceleration.value; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "disable_fan_first_layers",                     [](auto *self) { return &self->disable_fan_first_layers.values; } },
    py_get_field<PrintConfig, int>                               { "draft_shield",                                 [](auto *self) { return (int) self->draft_shield.value; } },
    py_get_field<PrintConfig, double>                            { "duplicate_distance",                           [](auto *self) { return self->duplicate_distance.value; } },
    py_get_field<PrintConfig, double>                            { "external_perimeter_acceleration",              [](auto *self) { return self->external_perimeter_acceleration.value; } },
    py_get_field<PrintConfig, double>                            { "extruder_clearance_height",                    [](auto *self) { return self->extruder_clearance_height.value; } },
    py_get_field<PrintConfig, double>                            { "extruder_clearance_radius",                    [](auto *self) { return self->extruder_clearance_radius.value; } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "extruder_colour",                              [](auto *self) { return &self->extruder_colour.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "fan_always_on",                                [](auto *self) { return &self->fan_always_on.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "fan_below_layer_time",                         [](auto *self) { return &self->fan_below_layer_time.values; } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "filament_colour",                              [](auto *self) { return &self->filament_colour.values; } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "filament_notes",                               [](auto *self) { return &self->filament_notes.values; } },
    py_get_field<PrintConfig, double>                            { "first_layer_acceleration",                     [](auto *self) { return self->first_layer_acceleration.value; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "first_layer_bed_temperature",                  [](auto *self) { return &self->first_layer_bed_temperature.values; } },
    py_get_field<PrintConfig, double>                            { "first_layer_extrusion_width",                  [](auto *self) { return self->first_layer_extrusion_width.value; } },
    py_get_field<PrintConfig, double>                            { "first_layer_height",                           [](auto *self) { return self->first_layer_height.value; } },
    py_get_field<PrintConfig, double>                            { "first_layer_speed",                            [](auto *self) { return self->first_layer_speed.value; } },
    py_get_field<PrintConfig, double>                            { "first_layer_infill_speed",                     [](auto *self) { return self->first_layer_infill_speed.value; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "first_layer_temperature",                      [](auto *self) { return &self->first_layer_temperature.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "full_fan_speed_layer",                         [](auto *self) { return &self->full_fan_speed_layer.values; } },
    py_get_field<PrintConfig, double>                            { "infill_acceleration",                          [](auto *self) { return self->infill_acceleration.value; } },
    py_get_field<PrintConfig, bool>                              { "infill_first",                                 [](auto *self) { return self->infill_first.value; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "max_fan_speed",                                [](auto *self) { return &self->max_fan_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "max_layer_height",                             [](auto *self) { return &self->max_layer_height.values; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "min_fan_speed",                                [](auto *self) { return &self->min_fan_speed.values; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "min_layer_height",                             [](auto *self) { return &self->min_layer_height.values; } },
    py_get_field<PrintConfig, double>                            { "max_print_height",                             [](auto *self) { return self->max_print_height.value; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "min_print_speed",                              [](auto *self) { return &self->min_print_speed.values; } },
    py_get_field<PrintConfig, double>                            { "min_skirt_length",                             [](auto *self) { return self->min_skirt_length.value; } },
    py_get_field<PrintConfig, const char*>                       { "notes",                                        [](auto *self) { return self->notes.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "custom_parameters_print",                      [](auto *self) { return self->custom_parameters_print.value.c_str(); } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "nozzle_diameter",                              [](auto *self) { return &self->nozzle_diameter.values; } },
    py_get_field<PrintConfig, bool>                              { "only_retract_when_crossing_perimeters",        [](auto *self) { return self->only_retract_when_crossing_perimeters.value; } },
    py_get_field<PrintConfig, bool>                              { "ooze_prevention",                              [](auto *self) { return self->ooze_prevention.value; } },
    py_get_field<PrintConfig, const char*>                       { "output_filename_format",                       [](auto *self) { return self->output_filename_format.value.c_str(); } },
    py_get_field<PrintConfig, double>                            { "perimeter_acceleration",                       [](auto *self) { return self->perimeter_acceleration.value; } },
    py_get_field<PrintConfig, const std::vector<std::string>*>   { "post_process",                                 [](auto *self) { return &self->post_process.values; } },
    py_get_field<PrintConfig, bool>                              { "prefer_clockwise_movements",                   [](auto *self) { return self->prefer_clockwise_movements.value; } },
    py_get_field<PrintConfig, const char*>                       { "printer_model",                                [](auto *self) { return self->printer_model.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "printer_notes",                                [](auto *self) { return self->printer_notes.value.c_str(); } },
    py_get_field<PrintConfig, double>                            { "resolution",                                   [](auto *self) { return self->resolution.value; } },
    py_get_field<PrintConfig, double>                            { "gcode_resolution",                             [](auto *self) { return self->gcode_resolution.value; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "retract_before_travel",                        [](auto *self) { return &self->retract_before_travel.values; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "retract_layer_change",                         [](auto *self) { return &self->retract_layer_change.values; } },
    py_get_field<PrintConfig, double>                            { "skirt_distance",                               [](auto *self) { return self->skirt_distance.value; } },
    py_get_field<PrintConfig, int>                               { "skirt_height",                                 [](auto *self) { return self->skirt_height.value; } },
    py_get_field<PrintConfig, int>                               { "skirts",                                       [](auto *self) { return self->skirts.value; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "slowdown_below_layer_time",                    [](auto *self) { return &self->slowdown_below_layer_time.values; } },
    py_get_field<PrintConfig, double>                            { "solid_infill_acceleration",                    [](auto *self) { return self->solid_infill_acceleration.value; } },
    py_get_field<PrintConfig, bool>                              { "spiral_vase",                                  [](auto *self) { return self->spiral_vase.value; } },
    py_get_field<PrintConfig, int>                               { "standby_temperature_delta",                    [](auto *self) { return self->standby_temperature_delta.value; } },
    py_get_field<PrintConfig, const std::vector<int>*>           { "temperature",                                  [](auto *self) { return &self->temperature.values; } },
    py_get_field<PrintConfig, int>                               { "threads",                                      [](auto *self) { return self->threads.value; } },
    py_get_field<PrintConfig, const char*>                       { "thumbnails",                                   [](auto *self) { return self->thumbnails.value.c_str(); } },
    py_get_field<PrintConfig, int>                               { "thumbnails_format",                            [](auto *self) { return (int) self->thumbnails_format.value; } },
    py_get_field<PrintConfig, double>                            { "top_solid_infill_acceleration",                [](auto *self) { return self->top_solid_infill_acceleration.value; } },
    py_get_field<PrintConfig, double>                            { "travel_acceleration",                          [](auto *self) { return self->travel_acceleration.value; } },
    py_get_field<PrintConfig, double>                            { "travel_short_distance_acceleration",           [](auto *self) { return self->travel_short_distance_acceleration.value; } },
    py_get_field<PrintConfig, const std::vector<unsigned char>*> { "wipe",                                         [](auto *self) { return &self->wipe.values; } },
    py_get_field<PrintConfig, bool>                              { "wipe_tower",                                   [](auto *self) { return self->wipe_tower.value; } },
    py_get_field<PrintConfig, double>                            { "wipe_tower_acceleration",                      [](auto *self) { return self->wipe_tower_acceleration.value; } },
    py_get_field<PrintConfig, double>                            { "wipe_tower_width",                             [](auto *self) { return self->wipe_tower_width.value; } },
    py_get_field<PrintConfig, double>                            { "wipe_tower_per_color_wipe",                    [](auto *self) { return self->wipe_tower_per_color_wipe.value; } },
    py_get_field<PrintConfig, double>                            { "wipe_tower_brim_width",                        [](auto *self) { return self->wipe_tower_brim_width.value; } },
    py_get_field<PrintConfig, double>                            { "wipe_tower_cone_angle",                        [](auto *self) { return self->wipe_tower_cone_angle.value; } },
    py_get_field<PrintConfig, double>                            { "wipe_tower_extra_spacing",                     [](auto *self) { return self->wipe_tower_extra_spacing.value; } },
    py_get_field<PrintConfig, double>                            { "wipe_tower_extra_flow",                        [](auto *self) { return self->wipe_tower_extra_flow.value; } },
    py_get_field<PrintConfig, double>                            { "wipe_tower_bridging",                          [](auto *self) { return self->wipe_tower_bridging.value; } },
    py_get_field<PrintConfig, int>                               { "wipe_tower_extruder",                          [](auto *self) { return self->wipe_tower_extruder.value; } },
    py_get_field<PrintConfig, const std::vector<double>*>        { "wiping_volumes_matrix",                        [](auto *self) { return &self->wiping_volumes_matrix.values; } },
    py_get_field<PrintConfig, bool>                              { "wiping_volumes_use_custom_matrix",             [](auto *self) { return self->wiping_volumes_use_custom_matrix.value; } },
    py_get_field<PrintConfig, double>                            { "z_offset",                                     [](auto *self) { return self->z_offset.value; } },
    py_get_field<PrintConfig, double>                            { "cff_perimeter_acceleration",                   [](auto *self) { return self->cff_perimeter_acceleration.value; } },
    py_get_field<PrintConfig, double>                            { "cff_infill_acceleration",                      [](auto *self) { return self->cff_infill_acceleration.value; } },
    py_get_field<PrintConfig, const char*>                       { "cff_sol_gcode",                                [](auto *self) { return self->cff_sol_gcode.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "cff_eol_gcode",                                [](auto *self) { return self->cff_eol_gcode.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "cff_python_script",                            [](auto *self) { return self->cff_python_script.value.c_str(); } },
    py_get_field<PrintConfig, const char*>                       { "cff_python_venv",                              [](auto *self) { return self->cff_python_venv.value.c_str(); } },
};

static PyObject *new_py_PrintConfig(FFPythonContext *py_ctx, const PrintConfig *obj)
{
    return py_PrintConfig_getset.py_new(py_ctx, py_ctx->PS_PrintConfigType, obj);
}

/*********************************************************************/
static py_getset<Surface, 15> py_Surface_getset = {
    "Surface",
    py_get_field<Surface, int>        { "surface_type",     [](auto *self)          { return (int) self->surface_type; } },
    py_get_field<Surface, PyObject *> { "expolygon",        [](auto *self, auto *c) { return expolygon_to_shapely(c, self->expolygon); } },
    py_get_field<Surface, double>     { "thickness",        [](auto *self)          { return self->thickness; } },
    py_get_field<Surface, int>        { "thickness_layers", [](auto *self)          { return (int) self->thickness_layers; } },
    py_get_field<Surface, double>     { "bridge_angle",     [](auto *self)          { return self->bridge_angle; } },
    py_get_field<Surface, int>        { "extra_perimeters", [](auto *self)          { return (int) self->extra_perimeters; } },
    py_get_field<Surface, double>     { "area",             [](auto *self)          { return self->area(); } },
    py_get_field<Surface, bool>       { "empty",            [](auto *self)          { return self->empty(); } },
    py_get_field<Surface, bool>       { "is_top",           [](auto *self)          { return self->is_top(); } },
    py_get_field<Surface, bool>       { "is_bottom",        [](auto *self)          { return self->is_bottom(); } },
    py_get_field<Surface, bool>       { "is_bridge",        [](auto *self)          { return self->is_bridge(); } },
    py_get_field<Surface, bool>       { "is_external",      [](auto *self)          { return self->is_external(); } },
    py_get_field<Surface, bool>       { "is_internal",      [](auto *self)          { return self->is_internal(); } },
    py_get_field<Surface, bool>       { "is_solid",         [](auto *self)          { return self->is_solid(); } },
    py_get_field<Surface, bool>       { "is_cff",           [](auto *self)          { return self->is_cff(); } },
};

/*********************************************************************/
using PS_Parameters = PerimeterGenerator::Parameters;

static py_getset<PS_Parameters, 16> py_Parameters_getset = {
    "Parameters",
    py_get_field<PS_Parameters, double>     { "layer_height",        [](auto *self)          { return self->layer_height; } },
    py_get_field<PS_Parameters, int>        { "layer_id",            [](auto *self)          { return self->layer_id; } },
    py_get_field<PS_Parameters, PyObject *> { "perimeter_flow",      [](auto *self, auto *c) { return new_py_Flow(c, &self->perimeter_flow); } },
    py_get_field<PS_Parameters, PyObject *> { "ext_perimeter_flow",  [](auto *self, auto *c) { return new_py_Flow(c, &self->ext_perimeter_flow); } },
    py_get_field<PS_Parameters, PyObject *> { "overhang_flow",       [](auto *self, auto *c) { return new_py_Flow(c, &self->overhang_flow); } },
    py_get_field<PS_Parameters, PyObject *> { "solid_infill_flow",   [](auto *self, auto *c) { return new_py_Flow(c, &self->solid_infill_flow); } },
    py_get_field<PS_Parameters, PyObject *> { "cff_perimeter_flow",  [](auto *self, auto *c) { return new_py_Flow(c, &self->cff_perimeter_flow); } },
    py_get_field<PS_Parameters, PyObject *> { "cff_infill_flow",     [](auto *self, auto *c) { return new_py_Flow(c, &self->cff_infill_flow); } },
    py_get_field<PS_Parameters, PyObject *> { "config",              [](auto *self, auto *c) { return new_py_PrintRegionConfig(c, &self->config); } },
    py_get_field<PS_Parameters, PyObject *> { "object_config",       [](auto *self, auto *c) { return new_py_PrintObjectConfig(c, &self->object_config); } },
    py_get_field<PS_Parameters, PyObject *> { "print_config",        [](auto *self, auto *c) { return new_py_PrintConfig(c, &self->print_config); } },
    py_get_field<PS_Parameters, bool>       { "spiral_vase",         [](auto *self)          { return self->spiral_vase; } },
    py_get_field<PS_Parameters, double>     { "scaled_resolution",   [](auto *self)          { return self->scaled_resolution; } },
    py_get_field<PS_Parameters, double>     { "ext_mm3_per_mm",      [](auto *self)          { return self->ext_mm3_per_mm; } },
    py_get_field<PS_Parameters, double>     { "mm3_per_mm",          [](auto *self)          { return self->mm3_per_mm; } },
    py_get_field<PS_Parameters, double>     { "mm3_per_mm_overhang", [](auto *self)          { return self->mm3_per_mm_overhang; } },
};

/*********************************************************************/
void ff_python_create_prusaslicer_types(FFPythonContext *py_ctx)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    py_ctx->PS_FlowType              = pyfuncs->PyType_FromSpec(&py_Flow_getset.m_spec);
    py_ctx->PS_ParametersType        = pyfuncs->PyType_FromSpec(&py_Parameters_getset.m_spec);
    py_ctx->PS_PrintRegionConfigType = pyfuncs->PyType_FromSpec(&py_PrintRegionConfig_getset.m_spec);
    py_ctx->PS_PrintObjectConfigType = pyfuncs->PyType_FromSpec(&py_PrintObjectConfig_getset.m_spec);
    py_ctx->PS_PrintConfigType       = pyfuncs->PyType_FromSpec(&py_PrintConfig_getset.m_spec);
    py_ctx->PS_SurfaceType           = pyfuncs->PyType_FromSpec(&py_Surface_getset.m_spec);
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
    PyObject *obj = py_Parameters_getset.py_new(py_ctx, py_ctx->PS_ParametersType, params);
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) obj;
}

/*********************************************************************/
FFPythonObject *ff_python_wrap_Surface(FFPythonContext *py_ctx, const Surface *surface)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    PyObject *obj = py_Surface_getset.py_new(py_ctx, py_ctx->PS_SurfaceType, surface);
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) obj;
}

/*********************************************************************/
#ifdef USE_WKB_FOR_SHAPELY
static size_t wkb_ring_size(const Polygon &ring)
{
    return 4 + (ring.points.size() + 1) * 16;
}

static uint8_t *wkb_write_ring(uint8_t *p, const Polygon &ring)
{
    uint32_t n = (uint32_t) ring.points.size() + 1;
    memcpy(p, &n, 4);
    p += 4;
    for (const Point &pt: ring.points) {
        double x = pt.x() * 1e-6;
        double y = pt.y() * 1e-6;
        memcpy(p, &x, 8);
        p += 8;
        memcpy(p, &y, 8);
        p += 8;
    }
    /* close ring: repeat first point */
    double x = ring.points[0].x() * 1e-6;
    double y = ring.points[0].y() * 1e-6;
    memcpy(p, &x, 8);
    p += 8;
    memcpy(p, &y, 8);
    p += 8;
    return p;
}

static size_t wkb_expolygon_size(const ExPolygon &ep)
{
    size_t sz = 1 + 4 + 4;
    sz += wkb_ring_size(ep.contour);
    for (const Polygon &hole: ep.holes)
        sz += wkb_ring_size(hole);
    return sz;
}

static uint8_t *wkb_write_expolygon(uint8_t *p, const ExPolygon &ep)
{
    uint32_t u32;
    *p++ = 1;
    u32 = 3;
    memcpy(p, &u32, 4);
    p += 4;
    u32 = (uint32_t)(1 + ep.holes.size());
    memcpy(p, &u32, 4);
    p += 4;
    p = wkb_write_ring(p, ep.contour);
    for (const Polygon &hole: ep.holes)
        p = wkb_write_ring(p, hole);
    return p;
}

#else

static PyObject *py_ring_coords_list(FFPythonContext *py_ctx, const Polygon &ring)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    size_t n = ring.points.size();
    PyObject *list = pyfuncs->PyList_New((Py_ssize_t)(n + 1));
    for (size_t i = 0; i <= n; i++) {
        const Point &pt = ring.points[i % n];
        PyObject *row = pyfuncs->PyList_New(2);
        pyfuncs->PyList_SetItem(row, 0, pyfuncs->PyFloat_FromDouble(pt.x() * 1e-6));
        pyfuncs->PyList_SetItem(row, 1, pyfuncs->PyFloat_FromDouble(pt.y() * 1e-6));
        pyfuncs->PyList_SetItem(list, (Py_ssize_t) i, row);
    }
    return list;
}

static PyObject *numpy_expolygon_to_shapely_polygon(FFPythonContext *py_ctx, const ExPolygon &ep, PyObject *numpy_array_fn)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyObject *shell_list = py_ring_coords_list(py_ctx, ep.contour);
    PyObject *shell_arr  = pyfuncs->PyObject_CallFunction(numpy_array_fn, "O", shell_list);
    pyfuncs->Py_DecRef(shell_list);
    PyObject *holes_list = pyfuncs->PyList_New((Py_ssize_t) ep.holes.size());
    for (size_t k = 0; k < ep.holes.size(); k++) {
        PyObject *hole_list = py_ring_coords_list(py_ctx, ep.holes[k]);
        PyObject *hole_arr  = pyfuncs->PyObject_CallFunction(numpy_array_fn, "O", hole_list);
        pyfuncs->Py_DecRef(hole_list);
        pyfuncs->PyList_SetItem(holes_list, (Py_ssize_t) k, hole_arr);
    }
    PyObject *poly = pyfuncs->PyObject_CallFunction(py_ctx->shapely_Polygon, "OO", shell_arr, holes_list);
    pyfuncs->Py_DecRef(shell_arr);
    pyfuncs->Py_DecRef(holes_list);
    return poly;
}
#endif

/*********************************************************************/
static PyObject *expolygon_to_shapely(FFPythonContext *py_ctx, const ExPolygon &ep)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
#ifdef USE_WKB_FOR_SHAPELY
    size_t sz = wkb_expolygon_size(ep);
    std::vector<uint8_t> buf(sz);
    wkb_write_expolygon(buf.data(), ep);
    PyObject *bytes_obj = pyfuncs->PyBytes_FromStringAndSize((const char *) buf.data(), (Py_ssize_t) sz);
    PyObject *result = pyfuncs->PyObject_CallFunction(py_ctx->shapely_from_wkb, "O", bytes_obj);
    pyfuncs->Py_DecRef(bytes_obj);
#else
    PyObject *numpy_array_fn = pyfuncs->PyObject_GetAttrString(py_ctx->numpy, "array");
    PyObject *result = numpy_expolygon_to_shapely_polygon(py_ctx, ep, numpy_array_fn);
    pyfuncs->Py_DecRef(numpy_array_fn);
#endif
    return result;
}

/*********************************************************************/
FFPythonObject *ff_python_wrap_ExPolygon(FFPythonContext *py_ctx, const ExPolygon *expolygon)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    PyObject *obj = expolygon_to_shapely(py_ctx, *expolygon);
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) obj;
}

/*********************************************************************/
FFPythonObject *ff_python_wrap_ExPolygons(FFPythonContext *py_ctx, const ExPolygons *expolygons)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate = pyfuncs->PyGILState_Ensure();
    PyObject *obj;
    if (expolygons == nullptr) {
        obj = Py_None_New(py_ctx);
    } else {
#ifdef USE_WKB_FOR_SHAPELY
        size_t sz = 1 + 4 + 4;
        for (const ExPolygon &ep: *expolygons)
            sz += wkb_expolygon_size(ep);
        std::vector<uint8_t> buf(sz);
        uint8_t *p = buf.data();
        uint32_t u32;
        *p++ = 1;
        u32 = 6;
        memcpy(p, &u32, 4);
        p += 4;
        u32 = (uint32_t) expolygons->size();
        memcpy(p, &u32, 4);
        p += 4;
        for (const ExPolygon &ep: *expolygons)
            p = wkb_write_expolygon(p, ep);
        PyObject *bytes_obj = pyfuncs->PyBytes_FromStringAndSize((const char *) buf.data(), (Py_ssize_t) sz);
        obj = pyfuncs->PyObject_CallFunction(py_ctx->shapely_from_wkb, "O", bytes_obj);
        pyfuncs->Py_DecRef(bytes_obj);
#else
        PyObject *numpy_array_fn  = pyfuncs->PyObject_GetAttrString(py_ctx->numpy, "array");
        PyObject *MultiPolygon_fn = pyfuncs->PyObject_GetAttrString(py_ctx->shapely_geometry, "MultiPolygon");
        PyObject *poly_list = pyfuncs->PyList_New((Py_ssize_t) expolygons->size());
        for (size_t i = 0; i < expolygons->size(); i++)
            pyfuncs->PyList_SetItem(poly_list, (Py_ssize_t) i,
                numpy_expolygon_to_shapely_polygon(py_ctx, (*expolygons)[i], numpy_array_fn));
        obj = pyfuncs->PyObject_CallFunction(MultiPolygon_fn, "O", poly_list);
        pyfuncs->Py_DecRef(poly_list);
        pyfuncs->Py_DecRef(MultiPolygon_fn);
        pyfuncs->Py_DecRef(numpy_array_fn);
#endif
    }
    pyfuncs->PyGILState_Release(gstate);
    return (FFPythonObject *) obj;
}

/*********************************************************************/
/* WKB parsing helpers for converting Python geometry back to C++   */
/*********************************************************************/
static inline uint32_t wkb_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint32_t wkb_u32_be(const uint8_t *p)
{
    return (uint32_t)p[3] | ((uint32_t)p[2] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[0] << 24);
}

static inline uint32_t wkb_u32(const uint8_t *p, bool le)
{
    return le ? wkb_u32_le(p) : wkb_u32_be(p);
}

static inline double wkb_f64(const uint8_t *p, bool le)
{
    double v;
    if (le) {
        memcpy(&v, p, 8);
    } else {
        uint8_t tmp[8];
        for (int i = 0; i < 8; i++)
            tmp[i] = p[7 - i];
        memcpy(&v, tmp, 8);
    }
    return v;
}

/* Parse a WKB MultiLineString into a sub-ExtrusionEntityCollection.
   Each LineString becomes an ExtrusionLoop (if closed) or ExtrusionPath (if open).
   The result is placed in out_sub, which must then be appended to the top-level
   m_perimeters as a single entity so that SupportSpotsGenerator can static_cast it. */
static void wkb_parse_toolpaths(
    const uint8_t *data, size_t len,
    const PerimeterGenerator::Parameters &params,
    ExtrusionEntityCollection &out_sub)
{
    if (len < 9)
        return;
    bool le = (data[0] == 1);
    uint32_t type = wkb_u32(data + 1, le);
    if (type != 5) { // 5 = MultiLineString
        BOOST_LOG_TRIVIAL(warning) << "CFF: expected WKB MultiLineString (type 5), got " << type;
        return;
    }
    uint32_t num_lines = wkb_u32(data + 5, le);
    const uint8_t *p   = data + 9;
    const uint8_t *end = data + len;

    ExtrusionAttributes attribs_outer{
        ExtrusionRole{ExtrusionRoleModifier::Perimeter | ExtrusionRoleModifier::CFF | ExtrusionRoleModifier::External},
        params.cff_perimeter_flow};
    ExtrusionAttributes attribs_inner{ExtrusionRole::CFFPerimeter, params.cff_perimeter_flow};

    for (uint32_t i = 0; i < num_lines; i++) {
        if (p + 9 > end)
            break;
        bool le2       = (p[0] == 1);
        /* type */     p += 5;
        uint32_t n_pts = wkb_u32(p, le2);
        p += 4;
        if (p + (size_t)n_pts * 16 > end)
            break;

        Points pts;
        pts.reserve(n_pts);
        for (uint32_t j = 0; j < n_pts; j++) {
            double x = wkb_f64(p,     le2);
            double y = wkb_f64(p + 8, le2);
            pts.emplace_back(coord_t(std::round(x * 1e6)), coord_t(std::round(y * 1e6)));
            p += 16;
        }

        if (pts.empty())
            continue;

        const ExtrusionAttributes &attribs = (i == 0) ? attribs_outer : attribs_inner;
        bool is_closed = (pts.size() > 2 && pts.front() == pts.back());
        if (is_closed) {
            Polyline pl;
            pl.points = std::move(pts);
            out_sub.append(ExtrusionLoop(ExtrusionPath(std::move(pl), attribs)));
        } else {
            Polyline pl;
            pl.points = std::move(pts);
            out_sub.append(ExtrusionPath(std::move(pl), attribs));
        }
    }
}

/* Parse a ring from WKB ring data (no geometry header, just num_points + coords).
   Advances *pp past the ring bytes.  The closing (duplicate) point is skipped. */
static Polygon wkb_parse_ring(const uint8_t **pp, const uint8_t *end, bool le)
{
    Polygon poly;
    if (*pp + 4 > end)
        return poly;
    uint32_t n_pts = wkb_u32(*pp, le);
    *pp += 4;
    if (*pp + (size_t)n_pts * 16 > end)
        return poly;
    poly.points.reserve(n_pts > 0 ? n_pts - 1 : 0);
    for (uint32_t j = 0; j < n_pts; j++) {
        double x = wkb_f64(*pp,     le);
        double y = wkb_f64(*pp + 8, le);
        *pp += 16;
        if (j + 1 < n_pts) // skip the closing (repeated) point
            poly.points.emplace_back(coord_t(std::round(x * 1e6)), coord_t(std::round(y * 1e6)));
    }
    return poly;
}

/* Parse a single WKB Polygon geometry (with byte-order + type header).
   Advances *pp past the geometry bytes. */
static ExPolygon wkb_parse_polygon(const uint8_t **pp, const uint8_t *end)
{
    ExPolygon ep;
    if (*pp + 9 > end)
        return ep;
    bool     le       = ((*pp)[0] == 1);
    /* type */         *pp += 5;
    uint32_t n_rings  = wkb_u32(*pp, le);
    *pp += 4;
    for (uint32_t r = 0; r < n_rings; r++) {
        Polygon poly = wkb_parse_ring(pp, end, le);
        if (r == 0)
            ep.contour = std::move(poly);
        else
            ep.holes.push_back(std::move(poly));
    }
    return ep;
}

/* Parse WKB Polygon or MultiPolygon into ExPolygons. */
static ExPolygons wkb_parse_leftover(const uint8_t *data, size_t len)
{
    ExPolygons result;
    if (len < 5)
        return result;
    bool     le   = (data[0] == 1);
    uint32_t type = wkb_u32(data + 1, le);
    if (type == 3) { // Polygon
        const uint8_t *p = data;
        result.push_back(wkb_parse_polygon(&p, data + len));
    } else if (type == 6) { // MultiPolygon
        uint32_t n_polys  = wkb_u32(data + 5, le);
        const uint8_t *p  = data + 9;
        const uint8_t *end = data + len;
        for (uint32_t i = 0; i < n_polys; i++)
            result.push_back(wkb_parse_polygon(&p, end));
    } else {
        BOOST_LOG_TRIVIAL(warning) << "CFF: unexpected WKB type for leftover polygon: " << type;
    }
    return result;
}

/*********************************************************************/
void ff_python_cff_output_to_perimeters(
    FFPythonContext *py_ctx,
    FFPythonObject  *py_result,
    const PerimeterGenerator::Parameters &params,
    ExtrusionEntityCollection &out_perimeters,
    ExPolygons &out_fill_expolygons)
{
    PythonFunctions *pyfuncs = &py_ctx->pyfuncs;
    PyGILState_STATE gstate  = pyfuncs->PyGILState_Ensure();

    // py_result is a tuple (toolpaths: MultiLineString, leftover_polygon)
    PyObject *py_toolpaths = pyfuncs->PyTuple_GetItem((PyObject *) py_result, 0); // borrowed
    PyObject *py_leftover  = pyfuncs->PyTuple_GetItem((PyObject *) py_result, 1); // borrowed

    // toolpaths → WKB → sub-ExtrusionEntityCollection → appended to out_perimeters
    // The sub-collection is required: SupportSpotsGenerator casts entities[i] directly
    // to ExtrusionEntityCollection*, so each surface's perimeters must be a sub-collection.
    {
        ExtrusionEntityCollection sub;
        if (py_toolpaths != nullptr && py_toolpaths != py_ctx->Py_None) {
            PyObject *wkb = pyfuncs->PyObject_CallFunction(py_ctx->shapely_to_wkb, "O", py_toolpaths);
            if (wkb != nullptr) {
                char *buf     = nullptr;
                Py_ssize_t sz = 0;
                if (pyfuncs->PyBytes_AsStringAndSize(wkb, &buf, &sz) == 0)
                    wkb_parse_toolpaths((const uint8_t *) buf, (size_t) sz, params, sub);
                pyfuncs->Py_DecRef(wkb);
            } else {
                pyfuncs->PyErr_Print();
            }
        }
        out_perimeters.append(std::move(sub));
    }

    // leftover polygon → WKB → ExPolygons
    if (py_leftover != nullptr && py_leftover != py_ctx->Py_None) {
        PyObject *wkb = pyfuncs->PyObject_CallFunction(py_ctx->shapely_to_wkb, "O", py_leftover);
        if (wkb != nullptr) {
            char *buf     = nullptr;
            Py_ssize_t sz = 0;
            if (pyfuncs->PyBytes_AsStringAndSize(wkb, &buf, &sz) == 0) {
                ExPolygons leftover = wkb_parse_leftover((const uint8_t *) buf, (size_t) sz);
                append(out_fill_expolygons, leftover);
            }
            pyfuncs->Py_DecRef(wkb);
        } else {
            pyfuncs->PyErr_Print();
        }
    }

    pyfuncs->PyGILState_Release(gstate);
}
