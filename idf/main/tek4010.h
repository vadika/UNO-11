#pragma once
#include "trace.h"

// 4010 page erase, graph mode, one polyline of full coordinates, alpha mode.
// Only consume this sequence. Ordinary console output (including ANSI) passes.
class Tek4010 {
public:
  struct Plot {
    xy::Point points[96];
    unsigned count;

    static int weight(xy::Point a, xy::Point b) {
      int dx = std::abs(a.x-b.x), dy = std::abs(a.y-b.y);
      return 1 + (dx > dy ? dx : dy);
    }

    void render(xy::Frame &out) const {
      auto first = points[0], last = points[count-1];
      // Retrace open lines instead of drawing a visible return stroke.
      int limit = first.x == last.x && first.y == last.y ? xy::samples : xy::samples/2;
      int length = 0, distance = 0, pos = 0;
      for (unsigned i=1; i<count; ++i) length += weight(points[i-1], points[i]);
      for (unsigned i=1; i<count; ++i) {
        auto a = points[i-1], b = points[i];
        distance += weight(a,b);
        int end = i + (limit-int(count)+1)*distance/length;
        int steps = end-pos;
        for (int j=0; j<steps; ++j)
          out[pos++] = {uint8_t(a.x+(b.x-a.x)*j/steps), uint8_t(a.y+(b.y-a.y)*j/steps)};
      }
      if (limit < xy::samples) {
        out[limit] = last;
        for (int i=1; i<limit; ++i) out[limit+i] = out[limit-i];
      }
    }
  };

  template<class Text, class Display>
  void put(uint8_t c, Text text, Display display) {
    if (prefix == 3) {
      if (c == 037) {
        if (!invalid && field == 0 && plot.count != 1) display(plot);
        prefix = 0;
        return;
      }
      if (c >= 040) {
        const uint8_t tag[] = {040,0140,040,0100};
        if (invalid || (c & 0340) != tag[field] || plot.count == 96) {
          invalid = true;
          return;
        }
        part[field++] = c & 31;
        if (field == 4) {
          int y = part[0]*32 + part[1], x = part[2]*32 + part[3];
          if (y > 779) invalid = true;
          else plot.points[plot.count++] = {uint8_t(255-x/4), uint8_t(31+y/4)};
          field = 0;
        }
        return;
      }
      prefix = 0;
    }
    if (prefix == 2 && c == 035) {
      prefix = 3;
      plot.count = field = 0;
      invalid = false;
      return;
    }
    if (prefix == 1 && c == 014) { prefix = 2; return; }
    if (prefix) text(033);
    if (prefix == 2) text(014);
    prefix = c == 033;
    if (!prefix) text(c);
  }

private:
  Plot plot;
  uint8_t prefix = 0, field = 0, part[4];
  bool invalid = false;
};
