#pragma once

#include "../base/rect.h"

typedef struct ff_matrix ff_matrix;

typedef enum ff_dx12_rotation
{
    ff_dx12_rotation_none, // DMDO_DEFAULT
    ff_dx12_rotation_90, // DMDO_90
    ff_dx12_rotation_180, // DMDO_180
    ff_dx12_rotation_270, // DMDO_270
    ff_dx12_rotation_count,
} ff_dx12_rotation;

typedef struct ff_dx12_target_size
{
    ff_point_size pixel_size;
    ff_dx12_rotation rotation;
    double dpi_scale;
} ff_dx12_target_size;

ff_dx12_target_size ff_dx12_target_size_make(size_t width, size_t height);
ff_point_size ff_dx12_target_size_physical_pixel_size(ff_dx12_target_size size);
ff_rect_float ff_dx12_target_size_logical_to_physical_rect(ff_dx12_target_size size, ff_rect_float rect);
bool ff_dx12_view_matrix(ff_dx12_target_size target_size, ff_rect_float view_rect, ff_rect_float world_rect, bool ignore_rotation, ff_matrix* matrix);
