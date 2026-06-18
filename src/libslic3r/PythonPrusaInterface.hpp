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

#ifndef slic3r_PythonPrusaInterface_hpp_
#define slic3r_PythonPrusaInterface_hpp_

struct FFPythonContext;
struct PyObject;
typedef PyObject FFPythonObject;

#include "ExtrusionEntityCollection.hpp"
#include "Surface.hpp"
#include "libslic3r/ExPolygon.hpp"

namespace Slic3r::PerimeterGenerator { struct Parameters; }

void ff_python_create_prusaslicer_types(FFPythonContext *py_ctx);
FFPythonObject *ff_python_create_dict(FFPythonContext *py_ctx);
FFPythonObject *ff_python_wrap_PerimeterGenerator_Parameters(FFPythonContext *py_ctx, const Slic3r::PerimeterGenerator::Parameters *params);
FFPythonObject *ff_python_wrap_Surface(FFPythonContext *py_ctx, const Slic3r::Surface *surface);
FFPythonObject *ff_python_wrap_ExPolygon(FFPythonContext *py_ctx, const Slic3r::ExPolygon *expolygon);
FFPythonObject *ff_python_wrap_ExPolygons(FFPythonContext *py_ctx, const Slic3r::ExPolygons *expolygons);
void ff_python_cff_output_to_perimeters(FFPythonContext *py_ctx, FFPythonObject *py_result,
    const Slic3r::PerimeterGenerator::Parameters &params,
    Slic3r::ExtrusionEntityCollection &out_perimeters,
    Slic3r::ExPolygons &out_fill_expolygons);

#endif
