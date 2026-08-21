#include "web/wire/wire.hpp"

#include <cstdint>
#include <cstdlib>
#include <string>

#include "harness.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// xorshift64*, JAMAIS rand() ni l'horloge : un échec doit se rejouer depuis
// sa seule graine.
struct Rng {
  uint64_t s;
  uint64_t next() {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 0x2545F4914F6CDD1DULL;
  }
  uint32_t below(uint32_t n) { return static_cast<uint32_t>(next() % n); }
};

size_t iterations() {
  // TERMOS_FUZZ_ITERS=1000000 à la demande ; borné dans la suite normale,
  // qui doit rester une suite.
  if (const char* e = ::getenv("TERMOS_FUZZ_ITERS")) {
    const long n = std::strtol(e, nullptr, 10);
    if (n > 0) return static_cast<size_t>(n);
  }
  return 2000;
}

}  // namespace

TEST(web_wire_fuzz_roundtrips_random_grids) {
  Rng rng{0x9E3779B97F4A7C15ULL};
  for (size_t it = 0; it < iterations(); ++it) {
    Grid g;
    g.tab = rng.next() & 0xFFFF;
    g.seq = rng.next() & 0xFFFF;
    g.cols = static_cast<uint16_t>(1 + rng.below(kMaxViewportCols));
    g.rows = static_cast<uint16_t>(1 + rng.below(16));
    for (uint16_t y = 0; y < g.rows; ++y) {
      WireRow row;
      row.y = y;
      uint32_t reste = g.cols;
      while (reste > 0) {
        WireRun run;
        run.count = static_cast<uint16_t>(1 + rng.below(reste));
        run.ch = static_cast<char32_t>(0x20 + rng.below(0x60));
        run.fg = Color::rgb(static_cast<uint8_t>(rng.next()), static_cast<uint8_t>(rng.next()),
                            static_cast<uint8_t>(rng.next()));
        run.bg = Color::indexed(static_cast<uint8_t>(rng.next()));
        run.attrs = static_cast<uint16_t>(rng.next() & kAttrMask);
        reste -= run.count;
        row.runs.push_back(run);
      }
      g.rows_data.push_back(std::move(row));
    }

    FromEngineDecoder d;
    d.feed(encode(FromEngine{g}));
    const auto got = d.next();
    REQUIRE(got.has_value());
    const Grid* back = std::get_if<Grid>(&*got);
    REQUIRE(back != nullptr);
    REQUIRE_EQ(back->rows_data.size(), g.rows_data.size());
    for (size_t y = 0; y < g.rows_data.size(); ++y) {
      REQUIRE_EQ(back->rows_data[y].runs.size(), g.rows_data[y].runs.size());
      for (size_t k = 0; k < g.rows_data[y].runs.size(); ++k) {
        const WireRun& a = g.rows_data[y].runs[k];
        const WireRun& b = back->rows_data[y].runs[k];
        REQUIRE(a.ch == b.ch && a.count == b.count && a.attrs == b.attrs);
        REQUIRE(a.fg == b.fg && a.bg == b.bg);
      }
    }
  }
}

TEST(web_wire_fuzz_never_crashes_on_mutated_bytes) {
  // LA PROPRIÉTÉ, ET ELLE SUFFIT : sur des octets abîmés, le décodeur rend
  // un message ou échoue -- il ne lit jamais hors bornes, n'alloue jamais
  // sans borne, et ne sort jamais autrement que par ces deux portes. C'est
  // sous ASan/UBSan que ce cas gagne sa vie.
  Grid g;
  g.tab = 1; g.seq = 1; g.cols = 8; g.rows = 2;
  for (uint16_t y = 0; y < 2; ++y) {
    WireRow row;
    row.y = y;
    row.runs.push_back(WireRun{U'x', Color::def(), Color::def(), 0, 8});
    g.rows_data.push_back(std::move(row));
  }
  const std::string sain = encode(FromEngine{g});

  Rng rng{0x123456789ABCDEFULL};
  for (size_t it = 0; it < iterations(); ++it) {
    std::string abime = sain;
    const uint32_t combien = 1 + rng.below(4);
    for (uint32_t k = 0; k < combien; ++k) {
      abime[rng.below(static_cast<uint32_t>(abime.size()))] =
          static_cast<char>(rng.next() & 0xFF);
    }
    FromEngineDecoder d;
    d.feed(abime);
    while (d.next().has_value()) {
    }
    CHECK(true);  // ne pas planter EST la propriété
  }
}
