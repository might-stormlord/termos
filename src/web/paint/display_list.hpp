#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "common/utf8.hpp"
#include "render/cell.hpp"
#include "render/width.hpp"
#include "web/dom/node.hpp"

namespace sshos::web::paint {

// UN SEGMENT DE TEXTE STYLÉ PORTANT SON DÉCALAGE SOURCE (décision 2).
// `col_source` a EXACTEMENT l'invariant de PlainTextPage::Row::col_offset
// (page.hpp:143-150) : UNE ENTRÉE PAR COLONNE RÉELLEMENT PEINTE, ni plus (une
// cellule sélectionnable et invisible) ni moins. Un glyphe pleine chasse en
// occupe DEUX, portant le même décalage.
struct Segment {
  std::string text;               // UTF-8 assaini : aucun octet de contrôle
  sshos::Style style;             // render/cell.hpp:63, TEL QUEL, pas un second type
  std::vector<size_t> col_source; // colonne -> décalage OCTET du flux décodé
  dom::NodeId node;               // hit-test et clic sur a[href]
};

struct RowLine {
  std::vector<Segment> segments;
};

// UN BLOC : l'unité de reconstruction, et c'est le MÊME découpage qu'une boîte
// de bloc au J4. Ce n'est donc PAS une structure du J2 à jeter.
//
// ⚠️ IL MANQUE `built_at_revision` ET `built_at_cols`, ET C'EST LA TÂCHE 7 QUI
// LES POSE, avec la marque monotone et son oracle O4. Les écrire ici serait
// deux champs ÉCRITS ET JAMAIS LUS -- de la mémoire en écriture seule, le
// défaut que le §15.1 n° 11 juge PIRE qu'une méthode sans appelant.
struct Block {
  dom::NodeId owner;
  std::vector<RowLine> rows;
};

class DisplayList {
 public:
  [[nodiscard]] uint32_t height() const {
    size_t n = 0;
    for (const Block& b : blocks_) n += b.rows.size();
    return static_cast<uint32_t>(n);
  }

  // ⚠️ LA RANGÉE HORS BORNES EST UNE RANGÉE VIDE, JAMAIS UN PLANTAGE : paint()
  // parcourt la fenêtre du viewport, qui dépasse TOUJOURS la fin du document
  // sur une page courte. Le static est LOCAL À LA FONCTION : un objet global
  // non trivial sous src/web/ s'exécuterait dans le DÉMON à chaque démarrage
  // du bureau (CMakeLists.txt:17 globe src/ en récursif).
  [[nodiscard]] const RowLine& row(uint32_t y) const {
    static const RowLine kVide;
    size_t reste = y;
    for (const Block& b : blocks_) {
      if (reste < b.rows.size()) return b.rows[reste];
      reste -= b.rows.size();
    }
    return kVide;
  }

  // LISENT LA LISTE, JAMAIS LA GRILLE (§9 et §12 du maître). Ce sont eux que
  // HtmlPage::text_in_range() et HtmlPage::source_at() appellent.
  // ⚠️ CE N'EST PAS source.substr(a, b-a) : sur `<b>gras</b>` ils rendent
  // « gras », jamais la balise.
  //
  // ⚠️ ORPHELINE DÉCLARÉE N° 13 DU §15.1, ET SON PARAGRAPHE EST RÉÉCRIT, PAS
  // RECOPIÉ. Au J1, `Page::text_in_range()` disait « c'est la contrainte qui
  // force la MISE EN PAGE à conserver la correspondance rangée -> décalage ».
  // Au J2 elle dit autre chose : c'est la contrainte qui force LA LISTE
  // D'AFFICHAGE à porter `col_source` PAR SEGMENT -- une correspondance par
  // rangée ne suffirait plus, puisqu'une rangée porte plusieurs styles et
  // plusieurs nœuds. Premier appelant de production : la sélection, J4 au plus
  // tôt. CE PARAGRAPHE DOIT ÊTRE RETIRÉ ce jour-là.
  [[nodiscard]] std::string text_in_range(size_t a, size_t b) const {
    const size_t lo = (a < b) ? a : b;
    const size_t hi = (a < b) ? b : a;
    std::string out;
    for (const Block& blk : blocks_) {
      for (const RowLine& r : blk.rows) {
        for (const Segment& s : r.segments) {
          // ON PARCOURT LE TEXTE PAR POINT DE CODE EN SUIVANT LA COLONNE :
          // col_source est indexé PAR COLONNE, pas par octet, et un glyphe
          // pleine chasse en occupe deux. Indexer par octet rendrait des
          // décalages faux dès le premier caractère accentué.
          size_t col = 0;
          size_t p = 0;
          while (p < s.text.size() && col < s.col_source.size()) {
            char32_t cp = 0;
            const size_t used = sshos::utf8_decode(s.text, p, cp);
            p += used;
            const size_t off = s.col_source[col];
            if (off >= lo && off < hi) out += sshos::encode_utf8(cp);
            // ⚠️ `col += w`, JAMAIS `++col` : col_source n'a AUCUNE entrée pour
            // un glyphe de largeur 0 (marque combinante), et une entrée par
            // colonne pour un glyphe pleine chasse. Avancer d'un par point de
            // code désynchroniserait la colonne du décalage dès le premier
            // idéogramme -- et la sélection du J4 en hériterait.
            col += static_cast<size_t>(sshos::char_width(cp));
          }
        }
      }
    }
    return out;
  }

  [[nodiscard]] std::optional<size_t> source_at(uint16_t x, uint32_t abs_row) const {
    size_t col = 0;
    for (const Segment& s : row(abs_row).segments) {
      if (x < col + s.col_source.size()) return s.col_source[x - col];
      col += s.col_source.size();
    }
    return std::nullopt;
  }

  // LE CLIC SUR a[href] (décision 4). Rend le NŒUD, pas l'URL : la résolution
  // relative appartient à web/engine, qui a la base.
  // ⚠️ ORPHELINE DÉCLARÉE : `Segment::node` est REMPLI dès cette tâche, donc il
  // lui faut un lecteur -- un champ écrit et non lu serait pire. Son appelant
  // de production est HtmlPage::link_at(), TÂCHE 11. RETIRER CE PARAGRAPHE ALORS.
  [[nodiscard]] dom::NodeId node_at(uint16_t x, uint32_t abs_row) const {
    size_t col = 0;
    for (const Segment& s : row(abs_row).segments) {
      if (x < col + s.col_source.size()) return s.node;
      col += s.col_source.size();
    }
    return dom::kNullNode;
  }

  // FRÈRE EXACT de PlainTextPage::layout_count_for_tests() (page.hpp:135). À
  // cette tâche il vaut le nombre TOTAL de blocs : rien n'est encore
  // incrémental. C'est la TÂCHE 7 qui le rend intéressant, en le faisant
  // retomber à zéro sur une seconde reconstruction sans mutation.
  [[nodiscard]] uint32_t blocks_rebuilt_for_tests() const { return rebuilt_; }

 private:
  friend class ReadingModeBuilder;  // le SEUL écrivain, comme Mutation l'est du DOM
  std::vector<Block> blocks_;
  uint32_t rebuilt_ = 0;
};

}  // namespace sshos::web::paint
