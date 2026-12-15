#pragma once

#include "../base/rect.h"

typedef struct ff_matrix
{
    float m[16]; // Row-vector convention
} ff_matrix;

ff_matrix ff_matrix_identity(void);
ff_matrix ff_matrix_multiply(const ff_matrix* l, const ff_matrix* r);
ff_matrix ff_matrix_transpose(const ff_matrix* value);
ff_matrix ff_matrix_translation(float x, float y, float z);
ff_matrix ff_matrix_scaling(float x, float y, float z);
bool ff_matrix_equal(const ff_matrix* l, const ff_matrix* r);

ff_point_float ff_matrix_transform_point(const ff_matrix* matrix, ff_point_float point);
