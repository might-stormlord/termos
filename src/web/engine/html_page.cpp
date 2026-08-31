#include "web/engine/html_page.hpp"

#include <algorithm>
#include <utility>

#include "common/utf8.hpp"
#include "render/width.hpp"

namespace sshos::web {
namespace {

// TROISIÈME COPIE DE push_cell DANS CE DÉPÔT, ET ELLE EST DÉCLARÉE COMME
// TELLE : les deux autres vivent anonymes dans web/renderer/renderer.cpp
// (RowBuilder) et web/engine/page.cpp. Les partager exigerait un en-tête neuf
// sous render/ pour trois lignes, et la fusion de plages porte déjà DEUX
// équivalences de mutation déclarées, au même argument (le nombre de plages
// est borné par `cols`, la largeur et le texte sont identiques fusionnés ou
// non). Cette duplication est un CHOIX, pas un oubli ; le jour où une
// quatrième apparaît, c'est l'extraction qu'il faut faire.
void push_cell(WireRow& row, char32_t ch, Color fg, Color bg, uint16_t attrs) {
  if (!row.runs.empty()) {
    WireRun& last = row.runs.back();
    if (last.ch == ch && last.fg == fg && last.bg == bg && last.attrs == attrs &&
        last.count < 0xFFFF) {
      ++last.count;
      return;
    }
  }
  row.runs.push_back(WireRun{ch, fg, bg, attrs, 1});
}

}  // namespace

HtmlPage::HtmlPage(std::string source, Url base)
    : src_(std::move(source)),
      doc_(std::move(base)),
      mut_(doc_),
      parser_(mut_, doc_.root()),
      dec_(text::Encoding::Utf8) {}

std::string_view HtmlPage::next_slice() {
  const size_t n = std::min(kFeedSlice, src_.size() - fed_);
  const std::string_view s(src_.data() + fed_, n);
  fed_ += n;
  return s;
}

Halt HtmlPage::layout(uint16_t cols, Interrupt& in) {
  cols_ = cols;
  while (!parse_done_) {
    switch (parser_.pump(in)) {
      case html::ParseStatus::Done:
        parse_done_ = true;
        break;
      case html::ParseStatus::Interrupted:
        // LE DOCUMENT RESTE À MI-CHEMIN, ET C'EST REPRENABLE : rien n'est
        // jeté, la prochaine passe reprend au même octet.
        return Halt::Stopped;
      case html::ParseStatus::NeedInput:
        // LA TRANCHE SUIVANTE. C'est ce bloc qui rend la reprise au milieu
        // d'un jeton exercée en PRODUCTION, sur chaque page. Au J5a les
        // tranches viennent de la socket : ce bloc ne change pas.
        if (fed_ >= src_.size()) {
          if (!closed_) {
            parser_.append(dec_.finish());
            parser_.close();
            closed_ = true;
          }
          break;
        }
        parser_.append(dec_.decode(next_slice()));
        break;
    }
  }
  // ⚠️ LA TÂCHE 3 INSÈRE ICI `maybe_restart_encoding()` (une seule fois par
  // document, `restarted_`), et la TÂCHE 9 la branche AwaitingScript du
  // switch ci-dessus. Les deux atterrissent dans une boucle qui TOURNE DÉJÀ.
  return builder_.rebuild(doc_, cols, in, list_);
}

void HtmlPage::paint(Grid& out, uint32_t scroll, uint16_t rows) const {
  out.cols = cols_;
  out.rows = rows;
  out.rows_data.clear();

  for (uint16_t y = 0; y < rows; ++y) {
    WireRow wr;
    wr.y = y;
    uint16_t x = 0;
    const uint32_t abs_row = scroll + y;
    // ⚠️ `scroll` EST UN uint32_t, COMME height() ET COMME TabState::scroll :
    // un uint16_t reproduirait le rebouclage silencieux au-delà de la rangée
    // 65 535 que la revue finale du J1 a corrigé (page.hpp:54-62).
    if (abs_row < height()) {
      for (const paint::Segment& s : list_.row(abs_row).segments) {
        size_t p = 0;
        while (p < s.text.size() && x < cols_) {
          char32_t cp = 0;
          const size_t used = utf8_decode(s.text, p, cp);
          p += used;
          const int w = char_width(cp);
          // Largeur 0 (marque combinante) : sautée, EXACTEMENT comme à la
          // construction de la rangée -- render/cell.hpp ne représente pas
          // les graphèmes composés d'un point de code combinant.
          if (w == 0) continue;
          if (x + w > cols_) break;
          push_cell(wr, cp, s.style.fg, s.style.bg, s.style.attrs);
          x = static_cast<uint16_t>(x + w);
        }
      }
    }
    for (; x < cols_; ++x) push_cell(wr, U' ', Color::def(), Color::def(), 0);
    out.rows_data.push_back(std::move(wr));
  }
}

uint32_t HtmlPage::height() const { return list_.height(); }

// LES DEUX CONVERSIONS SourcePos <-> size_t DU MOTEUR, ET ELLES SONT ICI, EN
// UN SEUL ENDROIT (règle R-C2). web/paint ne connaît que des size_t nus.
std::string HtmlPage::text_in_range(SourcePos a, SourcePos b) const {
  return list_.text_in_range(a.offset, b.offset);
}

std::optional<SourcePos> HtmlPage::source_at(uint16_t x, uint16_t y, uint32_t scroll) const {
  const std::optional<size_t> off = list_.source_at(x, scroll + y);
  if (!off) return std::nullopt;
  return SourcePos{*off};
}

}  // namespace sshos::web
