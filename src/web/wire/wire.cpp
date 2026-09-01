#include "web/wire/wire.hpp"

#include "common/overloaded.hpp"
#include "common/wirebuf.hpp"

namespace sshos::web {
namespace {

enum class ToTag : uint8_t {
  Open = 1, Close = 2, Navigate = 3, Viewport = 4,
  KeyIn = 5, MouseIn = 6, Credit = 7, Stop = 8,
  HistoryBack = 9, HistoryForward = 10,
};

enum class FromTag : uint8_t { Grid = 1, Status = 2 };

void put_color(ByteSink& w, const Color& c) {
  w.u8(static_cast<uint8_t>(c.kind));
  w.u8(c.idx);
  w.u8(c.r);
  w.u8(c.g);
  w.u8(c.b);
}

// Rend false si le pair a annoncé un ColorKind qui n'existe pas. `enum class`
// + refus explicite : un entier nu confondrait un jour SGR 39 avec la couleur
// indexée 7, c'est déjà écrit en face de ColorKind (render/cell.hpp).
[[nodiscard]] bool get_color(ByteReader& r, Color& out) {
  const uint8_t kind = r.u8();
  if (kind > static_cast<uint8_t>(ColorKind::Rgb)) return false;
  out.kind = static_cast<ColorKind>(kind);
  out.idx = r.u8();
  out.r = r.u8();
  out.g = r.u8();
  out.b = r.u8();
  return true;
}

std::string envelope(uint8_t tag, const std::string& body) {
  std::string out;
  ByteSink w(out);
  w.u8(tag);
  w.u32(static_cast<uint32_t>(body.size()));
  out += body;
  return out;
}

}  // namespace

std::string encode(const ToEngine& m) {
  std::string b;
  ByteSink w(b);
  uint8_t tag = 0;
  // std::visit EXHAUSTIF : pas de `default`, pas de `auto&&`. Ajouter un
  // message sans l'encoder ne compile pas, et le compilateur nomme le type.
  std::visit(overloaded{
                 [&](const Open& x) { tag = static_cast<uint8_t>(ToTag::Open); w.u32(x.tab); },
                 [&](const Close& x) { tag = static_cast<uint8_t>(ToTag::Close); w.u32(x.tab); },
                 [&](const Navigate& x) {
                   tag = static_cast<uint8_t>(ToTag::Navigate);
                   w.u32(x.tab);
                   w.str(x.url);
                 },
                 [&](const Viewport& x) {
                   tag = static_cast<uint8_t>(ToTag::Viewport);
                   w.u32(x.tab); w.u16(x.cols); w.u16(x.rows);
                 },
                 [&](const KeyIn& x) {
                   tag = static_cast<uint8_t>(ToTag::KeyIn);
                   w.u32(x.tab); w.u32(x.in_seq); w.u16(x.key);
                   w.u32(static_cast<uint32_t>(x.ch)); w.u8(x.mods);
                 },
                 [&](const MouseIn& x) {
                   tag = static_cast<uint8_t>(ToTag::MouseIn);
                   w.u32(x.tab); w.u32(x.in_seq); w.u8(x.action); w.u8(x.button);
                   w.u16(x.x); w.u16(x.y); w.u8(x.mods);
                 },
                 [&](const Credit& x) {
                   tag = static_cast<uint8_t>(ToTag::Credit);
                   w.u32(x.tab); w.u32(x.seq);
                 },
                 [&](const Stop& x) { tag = static_cast<uint8_t>(ToTag::Stop); w.u32(x.tab); },
                 [&](const HistoryBack& x) {
                   tag = static_cast<uint8_t>(ToTag::HistoryBack);
                   w.u32(x.tab);
                 },
                 [&](const HistoryForward& x) {
                   tag = static_cast<uint8_t>(ToTag::HistoryForward);
                   w.u32(x.tab);
                 },
             },
             m);
  return envelope(tag, b);
}

std::string encode(const FromEngine& m) {
  std::string b;
  ByteSink w(b);
  uint8_t tag = 0;
  std::visit(overloaded{
                 [&](const Grid& g) {
                   tag = static_cast<uint8_t>(FromTag::Grid);
                   w.u32(g.tab); w.u32(g.seq); w.u16(g.cols); w.u16(g.rows);
                   w.u32(static_cast<uint32_t>(g.rows_data.size()));
                   for (const WireRow& row : g.rows_data) {
                     w.u16(row.y);
                     w.u32(static_cast<uint32_t>(row.runs.size()));
                     for (const WireRun& run : row.runs) {
                       w.u32(static_cast<uint32_t>(run.ch));
                       put_color(w, run.fg);
                       put_color(w, run.bg);
                       w.u16(run.attrs);
                       w.u16(run.count);
                     }
                   }
                 },
                 [&](const Status& s) {
                   tag = static_cast<uint8_t>(FromTag::Status);
                   w.u32(s.tab); w.u32(s.in_seq);
                   w.str(s.title); w.str(s.url);
                 },
             },
             m);
  return envelope(tag, b);
}

std::optional<ToEngine> ToEngineDecoder::next() {
  const std::optional<Frame> f = frames_.peek();
  if (!f) return std::nullopt;

  ByteReader r(f->body);
  std::optional<ToEngine> out;

  switch (static_cast<ToTag>(f->tag)) {
    case ToTag::Open:  { Open x;  x.tab = r.u32(); out = ToEngine{x}; break; }
    case ToTag::Close: { Close x; x.tab = r.u32(); out = ToEngine{x}; break; }
    case ToTag::Stop:  { Stop x;  x.tab = r.u32(); out = ToEngine{x}; break; }
    case ToTag::HistoryBack:    { HistoryBack x;    x.tab = r.u32(); out = ToEngine{x}; break; }
    case ToTag::HistoryForward: { HistoryForward x; x.tab = r.u32(); out = ToEngine{x}; break; }
    case ToTag::Navigate: {
      Navigate x;
      x.tab = r.u32();
      x.url = r.str();
      if (x.url.size() > kMaxUrlBytes) { frames_.fail(); return std::nullopt; }
      out = ToEngine{std::move(x)};
      break;
    }
    case ToTag::Viewport: {
      Viewport x;
      x.tab = r.u32(); x.cols = r.u16(); x.rows = r.u16();
      if (x.cols > kMaxViewportCols || x.rows > kMaxViewportRows) {
        frames_.fail();
        return std::nullopt;
      }
      out = ToEngine{x};
      break;
    }
    case ToTag::KeyIn: {
      KeyIn x;
      x.tab = r.u32(); x.in_seq = r.u32(); x.key = r.u16();
      x.ch = static_cast<char32_t>(r.u32()); x.mods = r.u8();
      out = ToEngine{x};
      break;
    }
    case ToTag::MouseIn: {
      MouseIn x;
      x.tab = r.u32(); x.in_seq = r.u32(); x.action = r.u8(); x.button = r.u8();
      x.x = r.u16(); x.y = r.u16(); x.mods = r.u8();
      out = ToEngine{x};
      break;
    }
    case ToTag::Credit: {
      Credit x;
      x.tab = r.u32(); x.seq = r.u32();
      out = ToEngine{x};
      break;
    }
    default:
      // TAG INCONNU = ÉCHEC. Voir le commentaire de la classe (wire.hpp).
      frames_.fail();
      return std::nullopt;
  }

  if (!r.exhausted()) { frames_.fail(); return std::nullopt; }
  frames_.consume();
  return out;
}

std::optional<FromEngine> FromEngineDecoder::next() {
  const std::optional<Frame> f = frames_.peek();
  if (!f) return std::nullopt;

  ByteReader r(f->body);
  std::optional<FromEngine> out;

  switch (static_cast<FromTag>(f->tag)) {
    case FromTag::Grid: {
      Grid g;
      g.tab = r.u32(); g.seq = r.u32(); g.cols = r.u16(); g.rows = r.u16();
      if (g.cols > kMaxViewportCols || g.rows > kMaxViewportRows) {
        frames_.fail();
        return std::nullopt;
      }
      const uint32_t nrows = r.u32();
      // BORNER AVANT DE RÉSERVER. Un moteur félon qui annonce 4 milliards de
      // rangées dans un corps de douze octets ferait allouer des gigaoctets
      // DANS LE DÉMON avant qu'on découvre qu'il n'y a rien à lire. Le
      // plafond de l'enveloppe ne suffit pas : il borne les octets REÇUS, pas
      // ce qu'on en déduit.
      if (!r.ok() || nrows > g.rows) { frames_.fail(); return std::nullopt; }
      g.rows_data.reserve(nrows);
      for (uint32_t i = 0; i < nrows; ++i) {
        WireRow row;
        row.y = r.u16();
        const uint32_t nruns = r.u32();
        if (!r.ok() || row.y >= g.rows || nruns > g.cols) {
          frames_.fail();
          return std::nullopt;
        }
        row.runs.reserve(nruns);
        uint32_t largeur = 0;
        for (uint32_t k = 0; k < nruns; ++k) {
          WireRun run;
          const uint32_t cp = r.u32();
          // SUBSTITUER, PAS ÉCHOUER (§6.3) : un point de code illégal est une
          // saleté, pas une violation -- il ne doit pas coûter l'onglet. Mais
          // il ne doit pas non plus atteindre Cell::ch, où char_width et
          // View::put raisonneraient sur une valeur impossible.
          run.ch = (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                       ? U'�'
                       : static_cast<char32_t>(cp);
          if (!get_color(r, run.fg) || !get_color(r, run.bg)) {
            frames_.fail();
            return std::nullopt;
          }
          run.attrs = r.u16();
          run.count = r.u16();
          if (!r.ok() || run.count == 0 || (run.attrs & ~kAttrMask) != 0) {
            frames_.fail();
            return std::nullopt;
          }
          // char_width, PAS run.count : voir la convention en face de
          // WireRun. Borner sur le compte nu laisserait une rangée de glyphes
          // pleine chasse déborder de la grille qu'elle déclare.
          largeur += static_cast<uint32_t>(char_width(run.ch)) * run.count;
          if (largeur > g.cols) { frames_.fail(); return std::nullopt; }
          row.runs.push_back(run);
        }
        g.rows_data.push_back(std::move(row));
      }
      out = FromEngine{std::move(g)};
      break;
    }
    case FromTag::Status: {
      Status s;
      s.tab = r.u32(); s.in_seq = r.u32();
      s.title = r.str(); s.url = r.str();
      if (s.title.size() > kMaxTitleBytes || s.url.size() > kMaxUrlBytes) {
        frames_.fail();
        return std::nullopt;
      }
      out = FromEngine{std::move(s)};
      break;
    }
    default:
      // TAG INCONNU = ÉCHEC. Voir le commentaire de la classe (wire.hpp) --
      // et c'est ICI, dans le sens moteur -> démon, que ce refus compte le
      // plus : ce décodeur lit ce que LE MOTEUR a produit, donc un tag
      // inconnu veut dire que le processus en face n'est pas celui que ce
      // démon a lancé.
      frames_.fail();
      return std::nullopt;
  }

  if (!r.exhausted()) { frames_.fail(); return std::nullopt; }
  frames_.consume();
  return out;
}

}  // namespace sshos::web
