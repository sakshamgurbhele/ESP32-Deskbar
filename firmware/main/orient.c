#include "orient.h"

#include <math.h>

int orient_classify(float x, float y, float z, int side_pos_y) {
    float ax = fabsf(x), ay = fabsf(y);
    if (fabsf(z) > 0.85f) return -1;  // flat on the desk (or face down)
    if (ay > 0.45f && ay > ax + 0.25f) return y > 0 ? (side_pos_y & 3) : ((side_pos_y + 2) & 3);
    if (ax > 0.45f && ax > ay + 0.25f) return 0;  // standing up
    return -1;
}
