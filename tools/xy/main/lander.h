#pragma once
#include "trace.h"
#include <algorithm>

namespace xy {
// Metres above the pad. Adjacent survey points are six metres apart.
inline float ground(float x) {
  constexpr int heights[] = {18,24,14,18,10,7,9,4,6,2,0,0,0,0,0,0,7,11,9,21,16};
  float u = (x + 60) / 6;
  int i = std::min(int(u), 19);
  return heights[i] + (u-i) * (heights[i+1]-heights[i]);
}

struct Lander {
  enum State { Flying, Landed, Crashed };
  State state = Flying;
  bool demo = true, paused = false;
  float x = -24, y = 64, vx = 4, vy = 0;
  int fuel = 14, burn = 0, hold = 0;

  void thrust(char k) {
    if (!fuel) return;
    if (k == ' ' && !burn) { burn = 20; --fuel; }
    if (k == 'j' || k == 'l') { vx += k == 'j' ? -2 : 2; --fuel; }
  }

  void key(char k) {
    if (k == 'r') { *this = Lander{}; demo = false; return; }
    if (state != Flying) return;
    if (k == 'p') paused = !paused;
    if (!paused && !demo) thrust(k);
  }

  void tick() {
    if (paused) return;
    if (state != Flying) {
      if (demo && ++hold == 150) *this = Lander{};
      return;
    }
    if (demo) {
      // Brake over the pad, then pulse the engine along a stopping curve.
      if (x >= 14 && vx > 0) thrust('j');
      if (vy < 0 && vy*vy > 3*y + 2.25f) thrust(' ');
    }
    constexpr float dt = .02f;
    float a = (burn ? 6.f : 0.f) - 1.62f;
    if (burn) --burn;
    x += vx * dt;
    y += (vy + a*dt/2) * dt;
    vy += a * dt;
    if (std::abs(x) > 49 || y > 74) {
      x = std::clamp(x, -49.f, 49.f);
      y = std::min(y, 74.f);
      state = Crashed;
      return;
    }
    float floor = std::max({ground(x-9), ground(x), ground(x+9)});
    if (y <= floor) {
      y = floor;
      state = x >= 9 && x <= 21 && std::abs(vx) <= 1 && vy >= -3 ? Landed : Crashed;
    }
  }

  const char *status() const {
    if (state == Landed) return "LANDED";
    if (state == Crashed) return "CRASH";
    if (paused) return "PAUSE";
    return demo ? "AUTO" : "FLY";
  }

  void draw(Frame &out, bool swap = false) const {
    auto plot = [swap](float x, float y) {
      // On the centered 2C53T, increasing GPIO42 voltage moves the trace left.
      uint8_t u = uint8_t(128 - 1.8f*x), v = uint8_t(128 + 1.8f*(y-40));
      return swap ? Point{v,u} : Point{u,v};
    };
    // Follow the ridge in both directions. Box the pad on the return pass.
    constexpr int beam = 28, detail = samples - 128 - 2*beam;
    int start = int((x+61)/2), n = 0;
    for (int i = 0; i < 120; ++i) {
      int t = (start+i) % 120, u = 60 - std::abs(2*t-120);
      if (t == 75 || t == 90) {
        int edge[] = {0,4,0,-2,-4};
        for (int j = 0; j < 5; ++j) out[n++] = plot(u, edge[t == 75 ? j : 4-j]);
      } else {
        out[n++] = plot(u, t > 75 && t < 90 ? -4 : ground(u));
      }
    }

    // The scope has no blanking input. Retrace the altitude line to close
    // the circuit between the terrain and the engine nozzle.
    float foot = ground(x), tip = burn && state == Flying ? std::max(-5.f, foot-y) : 3;
    for (int i = 0; i < beam; ++i)
      out[n+i] = out[samples-1-i] = plot(x, foot+(y+tip-foot)*i/beam);
    auto p = [&](int dx, float dy) { return plot(x+dx, y+dy); };
    if (state == Crashed) {
      Point burst[] = {p(0,3),p(-12,1),p(-4,6),p(-11,14),p(-3,10),p(0,19),
                       p(3,10),p(11,14),p(4,6),p(12,1),p(3,3),p(0,-3)};
      path<detail>(out+n+beam, burst);
    } else {
      bool flag = state == Landed;
      Point craft[] = {p(0,tip),p(-3,3),p(-6,6),p(-9,0),p(-11,0),p(-9,0),
                       p(-6,6),p(-6,10),p(-3,14),flag ? p(0,14) : p(-3,10),
                       flag ? p(0,23) : p(3,10),flag ? p(7,21) : p(3,14),
                       flag ? p(0,19) : p(-3,14),p(0,14),
                       p(3,14),p(6,10),p(6,6),p(9,0),p(11,0),p(9,0),
                       p(6,6),p(-6,6),p(6,6),p(3,3)};
      path<72>(out+n+28, craft);
    }
  }
};
}
