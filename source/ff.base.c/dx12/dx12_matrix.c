#include "pch.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "dx12/dx12_matrix.h"

static_assert(sizeof(ff_matrix) == 64, "ff_matrix size changed");

ff_matrix ff_matrix_identity(void)
{
    ff_matrix matrix = { 0 };
    matrix.m[0] = 1.0f;
    matrix.m[5] = 1.0f;
    matrix.m[10] = 1.0f;
    matrix.m[15] = 1.0f;
    return matrix;
}

ff_matrix ff_matrix_multiply(const ff_matrix* l, const ff_matrix* r)
{
    ff_matrix matrix = { 0 };

    for (size_t row = 0; row < 4; row++)
    {
        for (size_t column = 0; column < 4; column++)
        {
            float sum = 0.0f;

            for (size_t i = 0; i < 4; i++)
            {
                sum += l->m[row * 4 + i] * r->m[i * 4 + column];
            }

            matrix.m[row * 4 + column] = sum;
        }
    }

    return matrix;
}

ff_matrix ff_matrix_transpose(const ff_matrix* value)
{
    ff_matrix matrix = { 0 };

    for (size_t row = 0; row < 4; row++)
    {
        for (size_t column = 0; column < 4; column++)
        {
            matrix.m[row * 4 + column] = value->m[column * 4 + row];
        }
    }

    return matrix;
}

ff_matrix ff_matrix_translation(float x, float y, float z)
{
    ff_matrix matrix = ff_matrix_identity();
    matrix.m[12] = x;
    matrix.m[13] = y;
    matrix.m[14] = z;
    return matrix;
}

ff_matrix ff_matrix_scaling(float x, float y, float z)
{
    ff_matrix matrix = { 0 };
    matrix.m[0] = x;
    matrix.m[5] = y;
    matrix.m[10] = z;
    matrix.m[15] = 1.0f;
    return matrix;
}

bool ff_matrix_equal(const ff_matrix* l, const ff_matrix* r)
{
    for (size_t i = 0; i < 16; i++)
    {
        FF_CHECK_RET_VAL(l->m[i] == r->m[i], false);
    }

    return true;
}

ff_point_float ff_matrix_transform_point(const ff_matrix* matrix, ff_point_float point)
{
    float x = point.x * matrix->m[0] + point.y * matrix->m[4] + matrix->m[12];
    float y = point.x * matrix->m[1] + point.y * matrix->m[5] + matrix->m[13];
    return ff_point_float_make(x, y);
}
