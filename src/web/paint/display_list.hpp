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
struct Block {
  dom::NodeId owner;
  std::vector<RowLine> rows;

  // LA LIGNE DE FLOTTAISON DE CE BLOC -- §10.1, tâche 7. Un bloc est PÉRIMÉ
  // ssi `doc.subtree_modified(owner) > built_at_revision`, ou si la largeur a
  // changé, ou si sa position (tête ou non) a changé. 0 est une valeur de
  // départ SANS DANGER : `Document::revision_` démarre à 0 et son premier
  // incrément (première mutation) le porte à 1, donc tout nœud VIVANT a déjà
  // été touché au moins une fois avant d'atteindre rebuild() -- built_at_revision
  // = 0 périme donc TOUJOURS un bloc neuf, jamais un bloc réellement à jour.
  uint64_t built_at_revision = 0;
  // ⚠️ UN CHANGEMENT DE LARGEUR N'EST PAS UNE MUTATION DU DOM : sans ce
  // champ, revision seule ne périmerait JAMAIS un bloc au redimensionnement,
  // et rebuild() ne produirait RIEN -- ÉCRAN BLANC AU PREMIER
  // REDIMENSIONNEMENT.
  uint16_t built_at_cols = 0;
  // ⚠️ LA TROISIÈME ENTRÉE DE PÉREMPTION, ET ELLE EST POSITIONNELLE. Le bloc
  // de TÊTE ne porte pas d'interligne (tâche 8, « la règle de l'interligne ») :
  // sa position dans la liste entre donc dans ce qui a été bâti, exactement
  // comme `cols`. Sans ce champ, un bloc qui passe de la tête au second rang
  // -- ce qu'un document.write du J3 produira -- garde un interligne manquant
  // que rien ne rend périmé.
  bool built_at_first = false;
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

  // FRÈRE EXACT de PlainTextPage::layout_count_for_tests() (page.hpp:135). Ne
  // compte que les blocs RÉELLEMENT rebâtis -- note_rebuilt() ci-dessous
  // n'incrémente que sur un bloc PÉRIMÉ effectivement reconstruit, jamais sur
  // un bloc sauté ou un bloc partiel interrompu. Un défilement (paint() seul,
  // à scroll variable) ne le fait JAMAIS bouger ; une largeur changée le fait
  // toujours bouger d'autant de blocs qu'il y en a.
  [[nodiscard]] uint32_t blocks_rebuilt_for_tests() const { return rebuilt_; }

 private:
  friend class ReadingModeBuilder;  // le SEUL écrivain, comme Mutation l'est du DOM

  // LES QUATRE VERBES QUE rebuild() EMPLOIE -- §10.2, tâche 7. Le contrat
  // d'interface de la tâche les taisait ; le corps de son étape 3 les écrit,
  // ce qui en fait la vérité. PRIVÉS, et ReadingModeBuilder en est le seul
  // ami, exactement comme Mutation l'est de Document : une liste d'affichage
  // qu'un second écrivain pourrait remodeler perdrait la propriété que
  // blocks_rebuilt_for_tests() existe pour rendre observable.

  // ALIGNE blocks_ SUR LA LISTE FRAÎCHE DES PROPRIÉTAIRES, calculée depuis
  // L'ARBRE à chaque appel de rebuild() -- jamais depuis la liste elle-même.
  // std::vector::resize() PRÉSERVE tout élément existant aux index qui
  // restent en place (ses estampilles y survivent intactes) ; il n'ajoute
  // que des Block{} par défaut aux index neufs (built_at_revision = 0, donc
  // toujours périmés) et ne fait que TRONQUER la queue si la liste rétrécit.
  // Une identité de propriétaire qui changerait À INDEX CONSTANT (un
  // réordonnancement) n'est PAS traitée ici : c'est la condition
  // `b.owner != proprietaires[i]` de rebuild() qui la détecte et force la
  // reconstruction de CE bloc précis, sans que resize_owners() ait besoin de
  // rien savoir des identités.
  void resize_owners(const std::vector<dom::NodeId>& proprietaires) {
    blocks_.resize(proprietaires.size());
  }

  // LE i-ÈME BLOC. Les bornes sont garanties par l'appelant : rebuild()
  // appelle toujours resize_owners() avant tout block_at() de la même passe.
  [[nodiscard]] Block& block_at(size_t i) { return blocks_[i]; }

  // ++rebuilt_ -- LE SEUL INCRÉMENT, et rebuild() ne l'appelle qu'après un
  // build_block() qui a rendu Halt::Done : un bloc sauté (non périmé) ou un
  // bloc partiel (Stopped) ne compte JAMAIS.
  void note_rebuilt() { ++rebuilt_; }

  // RECALCULE LES HAUTEURS -- appelé aux trois SORTIES de rebuild() (les deux
  // Halt::Stopped et le Halt::Done final), jamais à l'intérieur de la boucle
  // par bloc visité. ⚠️ NE FAIT RIEN À CETTE TÂCHE, ET C'EST HONNÊTE : height()
  // et row() restent des parcours O(blocs) sur blocks_, déjà exacts à tout
  // instant (bloc complet, partiel après un Stop, ou pas encore reconstruit)
  // sans aucun état mis en cache. reindex() existe pour que les points
  // d'appel soient posés au bon endroit le jour où un état qui en a besoin
  // apparaît -- APPELANT DE PRODUCTION ATTENDU : TÂCHE 8 (le mode lecture
  // complet, qui ajoute l'interligne et le style par élément à Block, deux
  // états qui pourraient vouloir un cache de hauteurs). CE COMMENTAIRE DOIT
  // ÊTRE RETIRÉ ce jour-là, et pas avant.
  void reindex() {}

  std::vector<Block> blocks_;
  uint32_t rebuilt_ = 0;
};

}  // namespace sshos::web::paint
