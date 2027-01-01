#include "lander.h"
#include "tek4010.h"
#include <cassert>
#include <cstdio>
#include <string>

using xy::Lander;

static void checkTerminal() {
  Tek4010 term;
  std::string text;
  int shown=0, cleared=0;
  auto feed = [&](const std::string &bytes) {
    for (unsigned char c : bytes)
      term.put(c, [&](uint8_t b){text += b;}, [&](const Tek4010::Plot &plot) {
        if (!plot.count) { ++cleared; return; }
        ++shown;
        xy::Frame f{};
        plot.render(f);
        assert(f[0].x == 255 && f[0].y == 31);
        assert(f[128].x == 0 && f[128].y == 225);
        assert(f[255].x >= 252); // Open strokes are retraced.
      });
  };
  std::string start = "\033\014\035", origin = " ` @";
  feed("\033[2Jplain");
  feed(start + origin + "8k?_" + "\037");
  feed(start + origin + "8k" + "\037");
  feed(start);
  for (int i=0; i<97; ++i) feed(origin);
  feed("\037");
  feed(start + "bad\037");
  feed(start + "\037# ");
  assert(shown == 1 && cleared == 1 && text == "\033[2Jplain# ");
}

static void checkTrace(const Lander &s) {
  xy::Frame a{}, b{};
  s.draw(a, false);
  s.draw(b, true);
  auto last = a[xy::samples-1];
  for (int i = 0; i < xy::samples; ++i) {
    auto p = a[i];
    assert(p.x == b[i].y && p.y == b[i].x);
    assert(p.x > 10 && p.x < 246 && p.y > 10 && p.y < 246);
    assert(std::abs(p.x-last.x) <= 10 && std::abs(p.y-last.y) <= 10);
    last = p;
  }
}

// During approach the cabin roof is the highest point above the ridge.
static int roofX(const Lander &s) {
  xy::Frame f;
  s.draw(f);
  xy::Point top = f[0];
  for (auto p : f) if (p.y > top.y) top = p;
  return 128 - top.x;
}

int main() {
  checkTerminal();
  Lander s;
  assert(roofX(s) < 0);
  for (char k : {'j', 'l'}) {
    Lander pilot;
    pilot.key('r');
    pilot.vx = 0;
    pilot.key(k);
    for (int i = 0; i < 50; ++i) pilot.tick();
    assert(k == 'j' ? roofX(pilot) < roofX(s) : roofX(pilot) > roofX(s));
  }
  for (int i = 0; i < 800 && s.state == Lander::Flying; ++i) {
    checkTrace(s);
    s.tick();
  }
  assert(s.state == Lander::Landed && s.fuel > 0);
  checkTrace(s);
  for (int i = 0; i < 160; ++i) s.tick();
  assert(s.state == Lander::Flying && s.y > 60);

  s.key('r');
  s.key('p');
  s.key(' ');
  s.tick();
  assert(s.y == 64 && s.fuel == 14);
  s.key('p');
  for (int i = 0; i < 700; ++i) s.tick();
  assert(s.state == Lander::Crashed);
  checkTrace(s);

  // Fly the approach with only the same discrete controls as USB.
  s.key('r');
  for (int t = 0; t < 800; ++t) {
    if (t >= 315 && (t-315) % 40 == 0) s.key(' ');
    if (t == 475 || t == 477) s.key('j');
    s.tick();
  }
  assert(!s.demo && s.state == Lander::Landed);
  for (auto k : {'j', 'l'}) {
    s.key('r');
    for (int i = 0; i < 120; ++i) {
      s.key(k);
      s.tick();
      checkTrace(s);
    }
    assert(s.state == Lander::Crashed && s.fuel == 0);
  }
  puts("Lander flights and X-Y traces passed");
}
