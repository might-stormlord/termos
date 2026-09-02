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

// ⚠️ RÉSIDU DÉCLARÉ, MESURÉ, ET NON CORRIGÉ AU J2 : `col_source` MÉLANGE DEUX
// SYSTÈMES DE COORDONNÉES DÈS QU'UN TEXTE PORTE UNE RÉFÉRENCE DE CARACTÈRE.
// `ReadingModeBuilder::continuer_noeud_texte()` calcule le décalage comme
// `doc.span(n)->begin + p`, où `p` indexe `doc.data(n)` -- c'est-à-dire le
// texte APRÈS résolution des entités -- pendant que `begin` est un décalage
// dans le FLUX. Les deux ne coïncident que si le nœud ne contient aucune
// référence. Mesuré par la revue finale sur `<p>a&amp;b&amp;c&amp;d&amp;e</p>` :
// la colonne 2 vise l'octet source 32 (`a` de `&amp;`) au lieu de 36 (`b`), et
// la colonne 8 vise 38 au lieu de 53.
//
// CE QUE CE N'EST PAS : une perte de contenu ni un décalage qui franchisse la
// borne d'un nœud. La dérive ne peut que RAPETISSER un décalage, jamais le
// faire sortir du nœud (le texte résolu est toujours plus court que sa
// source) -- `HtmlPage::row_of_fragment()` rend donc toujours la bonne rangée,
// et `text_in_range()`/`source_at()` restent l'orpheline déclarée n° 13.
//
// POURQUOI CE N'EST PAS CORRIGÉ ICI : la correction exacte demande un
// décalage source PAR POINT DE CODE, transporté du tokeniseur (qui le connaît,
// `CharacterToken::offset`) jusqu'au nœud Text -- or `Mutation::append_data()`
// fond mille jetons en UN nœud et ne garde qu'une ÉTENDUE. C'est un champ de
// plus par nœud Text dans `web/dom`, sur le chemin le plus chaud du jalon.
// La sélection du J4 en héritera : ce paragraphe DOIT être traité avant, et
// retiré alors.

// LA COLONNE SANS SOURCE (tâche 8). `col_source` garde son invariant -- UNE
// entrée par colonne réellement peinte (§10.1) -- mais une puce, un préfixe
// de citation, un filet ou un retrait ne SONT PAS dans le document. Les
// rendre sélectionnables mettrait « • » et « │ » dans le presse-papiers de
// l'utilisateur, et source_at() rendrait un décalage qui ne désigne rien.
// source_at() rend nullopt dessus, text_in_range() les saute.
// Cas : web_paint_source_at_returns_nothing_on_a_decoration_column
inline constexpr size_t kNoSource = static_cast<size_t>(-1);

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

  // ⚠️ SYMÉTRIQUE DE built_at_first, MÊME RAISON, MÊME DÉFAUT ÉVITÉ (tâche 8).
  // Le DERNIER propriétaire de block_owners() porte, EN PLUS de ses rangées
  // propres, LA rangée vide qui clôt le document (justifiée empiriquement par
  // web_paint_reading_mode_head_and_comments_paint_nothing -- « seul » +
  // « son interligne de fin » -- et par web_paint_reading_mode_puts_a_blank_
  // row_between_two_blocks, dont les DEUX comptes de hauteur, 2 et 4, ne
  // s'expliquent QUE par une rangée finale, jamais par le seul interligne
  // EN TÊTE des quatre clauses). Sans ce champ, un bloc qui cesse d'être le
  // dernier -- ce qu'un document.write ou un ajout de nœud produira -- garde
  // une rangée de fin qui ne devrait plus être la sienne, et rien ne le
  // périme : exactement le défaut que built_at_first a été ajouté pour
  // éviter côté tête, reproduit côté queue si ce champ manquait.
  bool built_at_last = false;
};

class DisplayList {
 public:
  // O(1) DEPUIS reindex() (tâche 8) : la hauteur totale est mise en cache
  // plutôt que resommée à chaque appel -- paint() (html_page.cpp) l'appelle
  // UNE FOIS PAR RANGÉE de la fenêtre, ce qui aurait fait un parcours
  // O(blocs) par rangée peinte, donc O(rangées × blocs) par trame.
  [[nodiscard]] uint32_t height() const { return hauteur_; }

  // ⚠️ LA RANGÉE HORS BORNES EST UNE RANGÉE VIDE, JAMAIS UN PLANTAGE : paint()
  // parcourt la fenêtre du viewport, qui dépasse TOUJOURS la fin du document
  // sur une page courte. Le static est LOCAL À LA FONCTION : un objet global
  // non trivial sous src/web/ s'exécuterait dans le DÉMON à chaque démarrage
  // du bureau (CMakeLists.txt:17 globe src/ en récursif).
  //
  // ⚠️ LOGARITHMIQUE DEPUIS LA VAGUE DE CORRECTION FINALE, ET C'EST LE FRÈRE
  // QUE `height()` AVAIT LAISSÉ DERRIÈRE LUI. `hauteur_` a été mis en cache
  // « précisément pour éviter O(rangées x blocs) par trame » (voir ci-dessus)
  // ; cette fonction-ci, une plus bas, portait EXACTEMENT le même profil et
  // n'avait pas été indexée. Mesuré sur un document de 20 000 `<p>` (40 000
  // rangées) : 20 trames de 50 rangées coûtent 2,3 ms EN HAUT du document et
  // **46,1 ms EN BAS**, soit 2,3 ms par trame au bas d'une page longue --
  // pour une fonction qui ne fait que trouver une rangée.
  // `reindex()` calcule déjà la somme ; il y range désormais la rangée de
  // DÉBUT de chaque bloc, et cette recherche devient une dichotomie.
  [[nodiscard]] const RowLine& row(uint32_t y) const {
    static const RowLine kVide;
    if (debuts_.empty() || y >= hauteur_) return kVide;
    // Le dernier bloc dont la rangée de début est <= y.
    size_t lo = 0, hi = debuts_.size() - 1;
    while (lo < hi) {
      const size_t mi = lo + (hi - lo + 1) / 2;
      if (debuts_[mi] <= y) lo = mi; else hi = mi - 1;
    }
    const Block& b = blocks_[lo];
    const size_t reste = y - debuts_[lo];
    if (reste < b.rows.size()) return b.rows[reste];
    return kVide;   // ne devrait pas arriver : y < hauteur_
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
            // UNE DÉCORATION (kNoSource) N'EST PAS DANS LE DOCUMENT : la
            // sauter est ce qui empêche « • » et « │ » d'entrer dans le
            // presse-papiers (tâche 8).
            if (off != kNoSource && off >= lo && off < hi) out += sshos::encode_utf8(cp);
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
      if (x < col + s.col_source.size()) {
        const size_t off = s.col_source[x - col];
        // UNE COLONNE DE DÉCORATION (tâche 8) NE DÉSIGNE RIEN DANS LE
        // DOCUMENT : une puce, un préfixe de citation, un filet ou un
        // retrait ne sont pas sélectionnables.
        if (off == kNoSource) return std::nullopt;
        return off;
      }
      col += s.col_source.size();
    }
    return std::nullopt;
  }

  // LE CLIC SUR a[href] (décision 4). Rend le NŒUD, pas l'URL : la résolution
  // relative appartient à web/engine, qui a la base.
  //
  // APPELANT DE PRODUCTION (tâche 11) : HtmlPage::link_at().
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
  // par bloc visité. BRANCHÉ À LA TÂCHE 8 : `hauteur_` met en cache la somme
  // des rangées de blocks_, exacte à tout instant (bloc complet, partiel
  // après un Stop, ou pas encore reconstruit) puisque reindex() est appelé à
  // CHAQUE sortie de rebuild(), jamais laissée périmer. Sans ce cache,
  // height() -- appelé une fois PAR RANGÉE par HtmlPage::paint() -- resommerait
  // tous les blocs à chaque rangée peinte.
  void reindex() {
    size_t n = 0;
    debuts_.clear();
    debuts_.reserve(blocks_.size());
    for (const Block& b : blocks_) {
      debuts_.push_back(static_cast<uint32_t>(n));
      n += b.rows.size();
    }
    hauteur_ = static_cast<uint32_t>(n);
  }

  std::vector<Block> blocks_;
  uint32_t rebuilt_ = 0;
  uint32_t hauteur_ = 0;
  // LA RANGÉE DE DÉBUT DE CHAQUE BLOC -- même cycle de vie que `hauteur_` :
  // écrite par reindex(), et reindex() est appelée à CHAQUE sortie de
  // rebuild(), jamais laissée périmer. Voir row().
  std::vector<uint32_t> debuts_;
};

}  // namespace sshos::web::paint
