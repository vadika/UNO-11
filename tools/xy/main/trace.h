#pragma once
#include <cmath>
#include <cstdint>

namespace xy {
constexpr int samples = 256;
constexpr int sampleUs = 20;
struct Point { uint8_t x, y; };
using Frame = Point[samples];

inline Point point(float x, float y) {
  return {uint8_t(128 + 86*x), uint8_t(128 + 86*y)};
}

// Traverse a closed path without jumping between strokes. There is no Z input.
template<int size = samples, int N>
void path(Point *out, const Point (&vertices)[N]) {
  static_assert(size % N == 0);
  constexpr int steps = size / N;
  for (int i = 0; i < N; ++i) {
    auto a = vertices[i], b = vertices[(i+1) % N];
    for (int j = 0; j < steps; ++j) {
      out[i*steps+j] = {uint8_t(a.x + (b.x-a.x)*j/steps),
                        uint8_t(a.y + (b.y-a.y)*j/steps)};
    }
  }
}

inline void draw(Frame &out, int pattern, float angle) {
  if (pattern == 1) {
    for (int i = 0; i < samples; ++i) {
      float t = i * (6.2831853f / samples);
      out[i] = point(cosf(t), sinf(t));
    }
    return;
  }
  float c = cosf(angle), s = sinf(angle);
  if (pattern == 2) {
    // Orthographic cube. Retracing the four depth edges closes the walk.
    constexpr int walk[] = {0,1,3,2,0,4,5,1,5,7,3,7,6,2,6,4};
    Point cube[16];
    for (int i = 0; i < 16; ++i) {
      int v = walk[i];
      float x = v & 1 ? .57f : -.57f;
      float y = v & 2 ? .57f : -.57f;
      float z = v & 4 ? .57f : -.57f;
      cube[i] = point(x*c + z*s, .8660254f*y + .5f*(x*s - z*c));
    }
    path(out, cube);
  } else {
    Point tip = point(c,s), tail = point(-c,-s);
    Point arrow[] = {tail, tip, point(.62f*c-.3f*s, .62f*s+.3f*c), tip,
                     point(.62f*c+.3f*s, .62f*s-.3f*c), tip, point(0,0), point(-.5f*c,-.5f*s)};
    path(out, arrow);
  }
}
}
