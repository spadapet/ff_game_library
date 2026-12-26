#include "pch.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "dx12/dx12_matrix.h"
#include "dx12/dx12_target_size.h"

static const ff_matrix s_rotate_matrices[ff_dx12_rotation_count][2] =
{
    {
        { .m = { 2, 0, 0, 0, 0, -2, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1 } },
        { .m = { 2, 0, 0, 0, 0, -2, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1 } },
    },
    {
        { .m = { 0, 2, 0, 0, 2, 0, 0, 0, 0, 0, 1, 0, -1, -1, 0, 1 } },
        { .m = { 2, 0, 0, 0, 0, -2, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1 } },
    },
    {
        { .m = { -2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, 1, -1, 0, 1 } },
        { .m = { 2, 0, 0, 0, 0, -2, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1 } },
    },
    {
        { .m = { 0, -2, 0, 0, -2, 0, 0, 0, 0, 0, 1, 0, 1, 1, 0, 1 } },
        { .m = { 2, 0, 0, 0, 0, -2, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1 } },
    },
};

ff_dx12_target_size ff_dx12_target_size_make(size_t width, size_t height)
{
    ff_dx12_target_size size = { 0 };
    size.pixel_size = ff_point_size_make(width, height);
    size.rotation = ff_dx12_rotation_none;
    size.dpi_scale = 1.0;
    return size;
}

ff_point_size ff_dx12_target_size_physical_pixel_size(ff_dx12_target_size size)
{
    FF_ASSERT_RET_VAL(size.rotation >= 0 && size.rotation < ff_dx12_rotation_count,
        ((ff_point_size){ 0 }));

    if (size.rotation == ff_dx12_rotation_90 || size.rotation == ff_dx12_rotation_270)
    {
        return ff_point_size_make(size.pixel_size.y, size.pixel_size.x);
    }

    return size.pixel_size;
}

ff_rect_float ff_dx12_target_size_logical_to_physical_rect(ff_dx12_target_size size, ff_rect_float rect)
{
    FF_ASSERT_RET_VAL(size.rotation >= 0 && size.rotation < ff_dx12_rotation_count,
        ((ff_rect_float){ 0 }));

    const float width = (float)size.pixel_size.x;
    const float height = (float)size.pixel_size.y;

    switch (size.rotation)
    {
        case ff_dx12_rotation_none:
            return rect;

        case ff_dx12_rotation_90:
            return ff_rect_float_make(rect.top, width - rect.right, rect.bottom, width - rect.left);

        case ff_dx12_rotation_180:
            return ff_rect_float_make(width - rect.right, height - rect.bottom,
                width - rect.left, height - rect.top);

        case ff_dx12_rotation_270:
            return ff_rect_float_make(height - rect.bottom, rect.left, height - rect.top, rect.right);

        default:
            FF_DEBUG_FAIL();
            return (ff_rect_float){ 0 };
    }
}

bool ff_dx12_view_matrix(ff_dx12_target_size target_size, ff_rect_float view_rect, ff_rect_float world_rect, bool ignore_rotation, ff_matrix* matrix)
{
    FF_ASSERT_RET_VAL(matrix, false);
    *matrix = ff_matrix_identity();

    FF_ASSERT_RET_VAL(target_size.rotation >= 0 && target_size.rotation < ff_dx12_rotation_count, false);
    FF_CHECK_RET_VAL(ff_rect_float_area(world_rect) != 0.0f, false);
    FF_CHECK_RET_VAL(ff_rect_float_area(view_rect) > 0.0f, false);

    ff_matrix translate = ff_matrix_translation(-world_rect.left, -world_rect.top, 0.0f);
    ff_matrix scale = ff_matrix_scaling(1.0f / ff_rect_float_width(world_rect), 1.0f / ff_rect_float_height(world_rect), 1.0f);
    const ff_matrix* rotate = &s_rotate_matrices[target_size.rotation][ignore_rotation ? 1 : 0];

    const ff_matrix translated_scale = ff_matrix_multiply(&translate, &scale);
    *matrix = ff_matrix_multiply(&translated_scale, rotate);
    return true;
}
