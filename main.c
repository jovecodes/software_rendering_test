#include "ceasy_window2.h"
#include "ceasy2.h"

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

int width = 1280;
int height = 720;

czWindow *window;

typedef struct {
    unsigned char r, g, b, a;
} Color;

typedef struct {
    float r, g, b, a;
} ColorF32;

Color *pixels;
unsigned int pixels_count;

void set_pixel_unchecked(int x, int y, Color value) {
    pixels[y * width + x] = value;
}

void set_pixel(int x, int y, Color value) {
    if (x >= 0 && x < width && y >= 0 && y < height) {
        pixels[y * width + x] = value;
    }
}

void draw_circle(int cx, int cy, int radius, Color color) {
    for (int y = -radius; y <= radius; y++) {
        for (int x = -radius; x <= radius; x++) {
            if (x * x + y * y <= radius * radius) {
                set_pixel(cx + x, cy + y, color);
            }
        }
    }
}

void clear_color(Color color) {
#ifdef __APPLE__
    memset_pattern4(pixels, &color, pixels_count * sizeof(Color));
#else
    size_t i = 0;
    const size_t block = 8;
    for (; i + block <= pixels_count; i += block) {
        pixels[i + 0] = color;
        pixels[i + 1] = color;
        pixels[i + 2] = color;
        pixels[i + 3] = color;
        pixels[i + 4] = color;
        pixels[i + 5] = color;
        pixels[i + 6] = color;
        pixels[i + 7] = color;
    }

    for (; i < pixels_count; ++i) {
        pixels[i] = color;
    }
#endif
}

typedef struct {
    float x, y;
    float u, v;
    ColorF32 color;
} Vertex;

static inline float edge_function(Vertex a, Vertex b, Vertex c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

void draw_triangle_textured(Vertex a, Vertex b, Vertex c, Color *texture, int texture_width, int texture_height) {
    float area = edge_function(a, b, c);
    if (area <= 0.0f) return;
    float inv_area = 1.0f / area;

    // Compute bounding box (clamped to screen)
    int min_x = MAX((int)floorf(MIN(MIN(a.x, b.x), c.x)), 0);
    int max_x = MIN((int)ceilf(MAX(MAX(a.x, b.x), c.x)), width);
    int min_y = MAX((int)floorf(MIN(MIN(a.y, b.y), c.y)), 0);
    int max_y = MIN((int)ceilf(MAX(MAX(a.y, b.y), c.y)), height);

    // Edge function coefficients (constant per triangle)
    float Aab = a.y - b.y;
    float Abc = b.y - c.y;
    float Aca = c.y - a.y;
    float Bab = b.x - a.x;
    float Bbc = c.x - b.x;
    float Bca = a.x - c.x;

    // Start at pixel center
    float start_x = min_x + 0.5f;
    float start_y = min_y + 0.5f;

    // Evaluate edge functions at the top-left of the bounding box
    Vertex p = {start_x, start_y};

    float w0_row = edge_function(b, c, p);
    float w1_row = edge_function(c, a, p);
    float w2_row = edge_function(a, b, p);

    ColorF32 dcolor_dx = {
        (a.color.r * Abc + b.color.r * Aca + c.color.r * Aab) * inv_area,
        (a.color.g * Abc + b.color.g * Aca + c.color.g * Aab) * inv_area,
        (a.color.b * Abc + b.color.b * Aca + c.color.b * Aab) * inv_area,
        (a.color.a * Abc + b.color.a * Aca + c.color.a * Aab) * inv_area,
    };

    ColorF32 dcolor_dy = {
        (a.color.r * Bbc + b.color.r * Bca + c.color.r * Bab) * inv_area,
        (a.color.g * Bbc + b.color.g * Bca + c.color.g * Bab) * inv_area,
        (a.color.b * Bbc + b.color.b * Bca + c.color.b * Bab) * inv_area,
        (a.color.a * Bbc + b.color.a * Bca + c.color.a * Bab) * inv_area,
    };

    ColorF32 color_row = {
        (a.color.r * w0_row + b.color.r * w1_row + c.color.r * w2_row) * inv_area,
        (a.color.g * w0_row + b.color.g * w1_row + c.color.g * w2_row) * inv_area,
        (a.color.b * w0_row + b.color.b * w1_row + c.color.b * w2_row) * inv_area,
        (a.color.a * w0_row + b.color.a * w1_row + c.color.a * w2_row) * inv_area,
    };

    float du_dx = (a.u * Abc + b.u * Aca + c.u * Aab) * inv_area;
    float dv_dx = (a.v * Abc + b.v * Aca + c.v * Aab) * inv_area;

    float du_dy = (a.u * Bbc + b.u * Bca + c.u * Bab) * inv_area;
    float dv_dy = (a.v * Bbc + b.v * Bca + c.v * Bab) * inv_area;

    float u_row = (a.u * w0_row + b.u * w1_row + c.u * w2_row) * inv_area;
    float v_row = (a.v * w0_row + b.v * w1_row + c.v * w2_row) * inv_area;

    for (int y = min_y; y < max_y; ++y) {
        float w0 = w0_row;
        float w1 = w1_row;
        float w2 = w2_row;

        ColorF32 color = color_row;
        float u = u_row;
        float v = v_row;

        for (int x = min_x; x < max_x; ++x) {
            if (w0 >= 0 && w1 >= 0 && w2 >= 0) {
                // TODO: This should use barycentric coordinates for projection correction but it's ok for now.

                int tex_x = (int)(fmodf(u, 1.0f) * texture_width);
                int tex_y = (int)(fmodf(v, 1.0f) * texture_height);
                Color texture_color = texture[tex_y * texture_width + tex_x];

                set_pixel_unchecked(x, y, (Color) {
                        (unsigned char) (texture_color.r * color.r),
                        (unsigned char) (texture_color.g * color.g),
                        (unsigned char) (texture_color.b * color.b),
                        (unsigned char) (texture_color.a * color.a)
                });
            }

            w0 += Abc; w1 += Aca; w2 += Aab;
            color.r += dcolor_dx.r;
            color.g += dcolor_dx.g;
            color.b += dcolor_dx.b;
            color.a += dcolor_dx.a;
            u += du_dx;
            v += dv_dx;
        }

        w0_row += Bbc;
        w1_row += Bca;
        w2_row += Bab;

        color_row.r += dcolor_dy.r;
        color_row.g += dcolor_dy.g;
        color_row.b += dcolor_dy.b;
        color_row.a += dcolor_dy.a;

        u_row += du_dy;
        v_row += dv_dy;
    }
}


void draw_triangle(Vertex a, Vertex b, Vertex c) {
    float area = edge_function(a, b, c);
    if (area <= 0.0f) return;
    float inv_area = 1.0f / area;

    // Compute bounding box (clamped to screen)
    int min_x = MAX((int)floorf(MIN(MIN(a.x, b.x), c.x)), 0);
    int max_x = MIN((int)ceilf(MAX(MAX(a.x, b.x), c.x)), width);
    int min_y = MAX((int)floorf(MIN(MIN(a.y, b.y), c.y)), 0);
    int max_y = MIN((int)ceilf(MAX(MAX(a.y, b.y), c.y)), height);

    // Edge function coefficients (constant per triangle)
    float Aab = a.y - b.y;
    float Abc = b.y - c.y;
    float Aca = c.y - a.y;
    float Bab = b.x - a.x;
    float Bbc = c.x - b.x;
    float Bca = a.x - c.x;

    // Start at pixel center
    float start_x = min_x + 0.5f;
    float start_y = min_y + 0.5f;

    // Evaluate edge functions at the top-left of the bounding box
    Vertex p = {start_x, start_y};

    float w0_row = edge_function(b, c, p);
    float w1_row = edge_function(c, a, p);
    float w2_row = edge_function(a, b, p);

    ColorF32 dcolor_dx = {
        (a.color.r * Abc + b.color.r * Aca + c.color.r * Aab) * inv_area,
        (a.color.g * Abc + b.color.g * Aca + c.color.g * Aab) * inv_area,
        (a.color.b * Abc + b.color.b * Aca + c.color.b * Aab) * inv_area,
        (a.color.a * Abc + b.color.a * Aca + c.color.a * Aab) * inv_area,
    };

    ColorF32 dcolor_dy = {
        (a.color.r * Bbc + b.color.r * Bca + c.color.r * Bab) * inv_area,
        (a.color.g * Bbc + b.color.g * Bca + c.color.g * Bab) * inv_area,
        (a.color.b * Bbc + b.color.b * Bca + c.color.b * Bab) * inv_area,
        (a.color.a * Bbc + b.color.a * Bca + c.color.a * Bab) * inv_area,
    };

    ColorF32 color_row = {
        (a.color.r * w0_row + b.color.r * w1_row + c.color.r * w2_row) * inv_area,
        (a.color.g * w0_row + b.color.g * w1_row + c.color.g * w2_row) * inv_area,
        (a.color.b * w0_row + b.color.b * w1_row + c.color.b * w2_row) * inv_area,
        (a.color.a * w0_row + b.color.a * w1_row + c.color.a * w2_row) * inv_area,
    };

    for (int y = min_y; y < max_y; ++y) {
        float w0 = w0_row;
        float w1 = w1_row;
        float w2 = w2_row;

        ColorF32 color = color_row;

        for (int x = min_x; x < max_x; ++x) {
            if (w0 >= 0 && w1 >= 0 && w2 >= 0) {
                set_pixel_unchecked(x, y, (Color) {
                        (unsigned char) (255.0f * color.r),
                        (unsigned char) (255.0f * color.g),
                        (unsigned char) (255.0f * color.b),
                        (unsigned char) (255.0f * color.a)
                });
            }

            w0 += Abc; w1 += Aca; w2 += Aab;
            color.r += dcolor_dx.r;
            color.g += dcolor_dx.g;
            color.b += dcolor_dx.b;
            color.a += dcolor_dx.a;
        }

        w0_row += Bbc;
        w1_row += Bca;
        w2_row += Bab;

        color_row.r += dcolor_dy.r;
        color_row.g += dcolor_dy.g;
        color_row.b += dcolor_dy.b;
        color_row.a += dcolor_dy.a;
    }
}

// Implementation of this nice article: https://jtsorlinis.github.io/rendering-tutorial/
void draw_triangle_slow(Vertex a, Vertex b, Vertex c) {
    float abc = edge_function(a, b, c);
    if (abc <= 0) return;

    // Get the bounding box of the triangle
    const int min_x = (int)floorf(MIN(MIN(a.x, b.x), c.x));
    const int min_y = (int)floorf(MIN(MIN(a.y, b.y), c.y));
    const int max_x = (int)ceilf(MAX(MAX(a.x, b.x), c.x));
    const int max_y = (int)ceilf(MAX(MAX(a.y, b.y), c.y));

    for (int x = min_x; x < max_x; ++x) {
        for (int y = min_y; y < max_y; ++y) {
            Vertex p;
            p.x = x + 0.5f;
            p.y = y + 0.5f;

            float abp = edge_function(a, b, p);
            float bcp = edge_function(b, c, p);
            float cap = edge_function(c, a, p);

            if (abp >= 0 && bcp >= 0 && cap >= 0) {
                float weight_a = bcp / abc;
                float weight_b = cap / abc;
                float weight_c = abp / abc;

                p.color.r = a.color.r * weight_a + b.color.r * weight_b + c.color.r * weight_c;
                p.color.g = a.color.g * weight_a + b.color.g * weight_b + c.color.g * weight_c;
                p.color.b = a.color.b * weight_a + b.color.b * weight_b + c.color.b * weight_c;
                p.color.a = a.color.a * weight_a + b.color.a * weight_b + c.color.a * weight_c;

                set_pixel(x, y, (Color) {
                        (unsigned char) (255.0f * p.color.r),
                        (unsigned char) (255.0f * p.color.g),
                        (unsigned char) (255.0f * p.color.b),
                        (unsigned char) (255.0f * p.color.a)
                });
            }
        }
    }
}

int main() {
    window = cz_window_create("Software Rendering", width, height, -1, -1, 0);

    stbi_set_flip_vertically_on_load(true);
    int banana_width, banana_height;
    unsigned char *banana_pixels = stbi_load("banana.png", &banana_width, &banana_height, NULL, 4);

    float scale_x, scale_y;
    cz_window_content_scale(window, &scale_x, &scale_y);
    width *= scale_x;
    height *= scale_y;

    pixels_count = width * height;
    pixels = malloc(pixels_count * sizeof(*pixels));

    int frame_count = 0;
    int fps = 0;
    clock_t last_time = clock();

    while (!cz_window_should_close(window)) {
        czWindowEvent event;
        while ((event = cz_window_poll_next_event(window)) != CZ_WINDOW_NO_EVENT) {}

        clear_color((Color) {.r = 255, .g = 255, .b = 255, .a = 255});

        int dx = width / 4;
        int dy = height / 4;
        int cx = width / 2;
        int cy = height / 2;

        // draw_triangle((Vertex){cx + dx, cy + dy, 0, 0, (ColorF32){1, 0, 0, 1}},
        //               (Vertex){cx - dx, cy + dy, 0, 0, (ColorF32){0, 1, 0, 1}},
        //               (Vertex){cx,      cy - dy, 0, 0, (ColorF32){0, 0, 1, 1}});

        draw_triangle_textured((Vertex){cx + dx, cy + dy, 0, 0, (ColorF32){1, 0, 0, 1}},
                      (Vertex){cx - dx, cy + dy, 1, 0, (ColorF32){0, 1, 0, 1}},
                      (Vertex){cx,      cy - dy, 0.5, 1, (ColorF32){0, 0, 1, 1}},
                      (Color *) banana_pixels, banana_width, banana_height);

        cz_window_set_pixels(window, (unsigned int*) pixels);        

        // FPS calculation
        frame_count++;
        clock_t current_time = clock();
        double elapsed = (double)(current_time - last_time) / CLOCKS_PER_SEC;

        if (elapsed >= 1.0) {
            fps = frame_count;
            frame_count = 0;
            last_time = current_time;
        }

        char title[512];
        snprintf(title, sizeof(title), "Software Rendering: %d FPS", fps);
        cz_window_set_title(window, title);

        cz_window_end_frame(window);
    }

    free(pixels);
    cz_window_destroy(window);
}
