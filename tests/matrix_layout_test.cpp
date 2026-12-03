#include "matrix_renderer.h"

#include <cassert>

int main() {
    static_assert(LED_PIN == 47);
    static_assert(MATRIX_WIDTH == 20);
    static_assert(MATRIX_HEIGHT == 16);
    static_assert(MATRIX_PHYSICAL_COLUMNS == 21);
    static_assert(PIXEL_COUNT == 336);
    static_assert(MATRIX_ROTATION_DEGREES == 0);

    assert(matrixPixelIndex(0, 15) == 0);
    assert(matrixPixelIndex(0, 0) == 15);
    assert(matrixPixelIndex(1, 0) == 16);
    assert(matrixPixelIndex(14, 15) == 224);
    assert(matrixPixelIndex(15, 15) == 256);

    bool mapped[PIXEL_COUNT] = {};
    for (uint8_t y = 0; y < MATRIX_HEIGHT; ++y) {
        for (uint8_t x = 0; x < MATRIX_WIDTH; ++x) {
            const size_t index = matrixPixelIndex(x, y);
            assert(index < PIXEL_COUNT);
            assert(index < 240 || index > 255);
            assert(!mapped[index]);
            mapped[index] = true;
        }
    }

    MatrixRenderer renderer;
    renderer.render(nullptr, 0, {1, 2, 3});
    for (size_t index = 0; index < PIXEL_COUNT; ++index) {
        const auto pixel = renderer.pixels()[index];
        if (index >= 240 && index <= 255) {
            assert(pixel.r == 0 && pixel.g == 0 && pixel.b == 0);
        } else {
            assert(pixel.r == 1 && pixel.g == 1 && pixel.b == 1);
        }
    }
}
