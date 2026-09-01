#include "web/paint/reading_mode.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "common/utf8.hpp"
#include "render/width.hpp"

namespace sshos::web::paint {
namespace {

// MÊME FRONTIÈRE que le premier embranchement de char_width() et que
// PlainTextPage (page.cpp) : C0, DEL et C1. Ne PAS élargir aux marques
// combinantes -- elles aussi de largeur 0, mais légitimes.
bool is_control(char32_t cp) { return cp < 0x20 || (cp >= 0x7F && cp < 0xA0); }
bool is_space(char32_t cp) { return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\f' || cp == '\r'; }

// LES PROPRIÉTAIRES DE BLOC -- §10.2, tâche 7. Les enfants DIRECTS de <body>
// qui peignent quelque chose : un Élément, et ni style, ni title, ni script
// (§10.3 -- MÊME LISTE que le saut de gather() ci-dessous, dupliquée à dessein,
// voir la décision transverse n° 5 du plan de jalon).
//
// ⚠️ CRITÈRE PUREMENT STRUCTUREL, JAMAIS UN gather() DE CONTENU. rebuild()
// l'appelle AVANT même son premier in.poll(), donc SANS Interrupt : une liste
// tronquée par une interruption survenue ICI romprait l'identité des blocs
// d'un appel au suivant -- resize_owners() perdrait des blocs déjà bâtis et
// correctement estampillés, sur la seule foi d'une liste incomplète. C'est
// aussi ce qui garde block_owners() bon marché À CHAQUE appel de rebuild(),
// y compris ceux qu'aucune mutation ni changement de largeur ne rend utiles.
//
// Un enfant dont le texte est entièrement blanc (ou vide) reste dans cette
// liste : c'est build_block(), plus bas, qui lui donne ZÉRO rangée -- ni
// contenu ni séparateur -- exactement comme l'ancien `continue` du corps
// d'avant cette tâche le faisait disparaître entièrement de la liste
// d'affichage.
std::vector<dom::NodeId> block_owners(const dom::Document& doc) {
  std::vector<dom::NodeId> out;
  const dom::NodeId body = doc.body();
  if (!body.valid()) return out;   // page vide : aucun propriétaire
  for (std::optional<dom::NodeId> c = doc.first_child(body); c; c = doc.next_sibling(*c)) {
    const std::optional<dom::NodeKind> k = doc.kind(*c);
    if (!k || *k != dom::NodeKind::Element) continue;
    const std::optional<std::string_view> nom = doc.local_name(*c);
    if (nom && (*nom == "style" || *nom == "title" || *nom == "script")) continue;
    out.push_back(*c);
  }
  return out;
}

}  // namespace

// UN SEGMENT PAR RANGÉE À CETTE TÂCHE : il n'y a pas encore d'emphase en ligne
// (em/strong/code : tâche 8), donc pas de changement de style à l'intérieur
// d'une rangée. Le jour où il y en aura, c'est CE point qui se coupe en
// plusieurs segments -- et col_source est déjà PAR SEGMENT pour ça.
RowLine ReadingModeBuilder::make_row(const std::vector<Glyph>& g, size_t debut, size_t fin,
                                     dom::NodeId owner) {
  Segment s;
  s.node = owner;
  for (size_t i = debut; i < fin; ++i) {
    s.text += encode_utf8(g[i].ch);
    for (int w = 0; w < g[i].width; ++w) s.col_source.push_back(g[i].offset);
  }
  RowLine r;
  if (!s.text.empty()) r.segments.push_back(std::move(s));
  return r;
}

// REPRISE MI-NŒUD TEXTE (tour de correction 1) : reprend le décodage de
// `r.noeud_texte` à `r.position` -- EXACTEMENT le corps de l'ancien
// `gather()` (tâche 7, §C2 de la revue de la tâche 2), sauf que `p` et
// `espace_en_attente` viennent de `r` et y sont laissés à jour si
// l'interruption tombe ici, plutôt que perdus au retour de la fonction.
//
// ⚠️ LE NŒUD A PU MOURIR ENTRE DEUX TENTATIVES : improbable (la marque
// aurait déjà rendu ce bloc périmé pour une autre raison, donc reparti à
// zéro plus haut dans rebuild()), mais un `std::optional` vide ne se
// déréférence jamais -- on traite l'absence comme « ce nœud est fini » et on
// continue le parcours, jamais un plantage.
bool ReadingModeBuilder::continuer_noeud_texte(const dom::Document& doc, Interrupt& in,
                                               Reprise& r) {
  const dom::NodeId n = r.noeud_texte;
  const std::optional<std::string_view> d_opt = doc.data(n);
  if (!d_opt) {
    r.noeud_texte = dom::kNullNode;
    return true;
  }
  const std::string_view d = *d_opt;
  const size_t base = doc.span(n)->begin;
  size_t& p = r.position;
  while (p < d.size()) {
    char32_t cp = 0;
    const size_t used = utf8_decode(d, p, cp);
    const size_t off = base + p;
    p += used;
    if (is_space(cp)) {
      // ESPACES RÉDUITS : une suite entière devient UN espace, et il porte le
      // décalage du PREMIER -- c'est ce qui garde source_at() pointé sur le
      // début de la suite plutôt qu'au milieu.
      if (!r.espace_en_attente && !r.glyphes.empty()) {
        r.espace_en_attente = true;
        r.glyphes.push_back(Glyph{U' ', 1, off});
      }
      continue;
    }
    r.espace_en_attente = false;
    if (is_control(cp)) cp = 0xFFFD;
    r.glyphes.push_back(Glyph{cp, char_width(cp), off});
    // LE DÉCODAGE EST DÉJÀ UNE BOUCLE LONGUE : céder la main ici borne aussi
    // tout ce qui suit, le repli ne travaillant que sur des glyphes déjà
    // décodés. Même ruling que T7-R3 du J1.
    in.poll();
    // `p` ET `espace_en_attente` SONT DÉJÀ À JOUR DANS `r` : la reprise est
    // exacte, jamais un octet perdu ni rejoué.
    if (in.stopped()) return false;
  }
  r.noeud_texte = dom::kNullNode;   // ce nœud est FINI
  return true;
}

// RASSEMBLE LE TEXTE D'UN SOUS-ARBRE, ESPACES RÉDUITS -- REPRENABLE.
//
// ⚠️ PILE EXPLICITE, JAMAIS LA PILE D'APPEL, ET C'EST UNE DÉVIATION DU CORPS DE
// LA TÂCHE 2 (constat C2 de la revue). Le corps écrivait `gather()` RÉCURSIVE,
// d'un niveau de pile par niveau d'imbrication, sans aucune borne de
// profondeur. Rien en amont ne borne la profondeur : `Loader::kMaxFileBytes`
// vaut 8 Mio et `Document::kMaxNodes` vaut 2²⁰, donc le constructeur d'arbre
// bâtit sans broncher un arbre profond de centaines de milliers de niveaux.
// MESURÉ, `ulimit -s` = 8192 : `"<html><body>" + "<b>"×45000` -- 135 018
// octets, soit 1,6 % du plafond que le chargeur accepte -- tuait le moteur en
// SIGSEGV.
//
// ⚠️ UNE PILE EXPLICITE PLUTÔT QU'UN `kMaxDepth`, ET C'EST LE POINT : un
// compteur de profondeur aurait TRONQUÉ le contenu au-delà de la borne, alors
// que « le mode lecture NE PERD JAMAIS DE CONTENU » est un invariant que ce
// fichier tient partout ailleurs (le glyphe plus large que la rangée passe
// quand même). La pile explicite ne perd rien.
//
// L'ORDRE DE DOCUMENT EST CONSERVÉ AU JETON PRÈS : les enfants sont empilés
// EN ORDRE INVERSE pour être dépilés dans l'ordre du document.
// ⚠️ LE DÉCALAGE D'UN OCTET DE DONNÉE EST `span.begin + i`, ET CET INVARIANT
// EST CELUI DU CONSTRUCTEUR D'ARBRE : un nœud Text est bâti par append_data()
// à partir de jetons CONTIGUS, et aucune transformation (référence de
// caractère, normalisation de fin de ligne) n'existe encore -- elles arrivent
// à la tâche 5, et c'est LÀ qu'il faudra porter le décalage jeton par jeton.
// ⚠️ CE COMMENTAIRE EST UNE DETTE NOMMÉE, à relire à la tâche 5.
//
// ⚠️ REPRENABLE DEPUIS LE TOUR DE CORRECTION 1 : `r.pile` porte la suite du
// parcours, `r.noeud_texte`/`r.position` le nœud interrompu s'il y en a un.
// Rend FAUX ssi interrompu -- `r` porte alors l'état exact pour reprendre.
bool ReadingModeBuilder::continuer_rassemblement(const dom::Document& doc, Interrupt& in,
                                                 Reprise& r) {
  if (r.noeud_texte.valid()) {
    if (!continuer_noeud_texte(doc, in, r)) return false;
  }
  std::vector<dom::NodeId> enfants;
  while (!r.pile.empty()) {
    if (in.stopped()) return false;
    const dom::NodeId n = r.pile.back();
    r.pile.pop_back();

    const std::optional<dom::NodeKind> k = doc.kind(n);
    if (!k) continue;
    if (*k == dom::NodeKind::Comment || *k == dom::NodeKind::DocumentType) continue;
    if (*k == dom::NodeKind::Element) {
      // `style`, `title` et les enfants du <head> ne peignent RIEN (§10.3). Au
      // J2 la liste est courte parce que le tokeniseur n'a pas encore de
      // RAWTEXT ; la tâche 8 la reprend en même temps que les autres éléments.
      const std::optional<std::string_view> nom = doc.local_name(n);
      if (nom && (*nom == "style" || *nom == "title" || *nom == "script")) continue;
      enfants.clear();
      for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
        enfants.push_back(*c);
      }
      for (size_t i = enfants.size(); i-- > 0;) r.pile.push_back(enfants[i]);
      continue;
    }
    if (*k != dom::NodeKind::Text) continue;

    r.noeud_texte = n;
    r.position = 0;
    if (!continuer_noeud_texte(doc, in, r)) return false;
  }
  return true;
}

// BÂTIT UN SEUL BLOC, EN REPRENANT `en_cours_` LÀ OÙ IL EN ÉTAIT.
// `b.owner`/`b.rows` sont déjà préparés par l'appelant (rebuild()) : soit ils
// portent la reprise d'une tentative précédente, soit ils viennent d'être
// remis à zéro pour un bloc neuf -- ce corps ne fait qu'AJOUTER des rangées.
Halt ReadingModeBuilder::build_block(const dom::Document& doc, uint16_t cols, bool premier,
                                     Interrupt& in, Block& b) {
  // TÂCHE 8 (la règle de l'interligne) : `premier` entre déjà dans la
  // condition de péremption de rebuild() (b.built_at_first) ; ce corps-ci ne
  // le lit pas encore -- il n'y a pas d'interligne à omettre au J2.
  (void)premier;

  Reprise& r = *en_cours_;  // posé par rebuild() avant l'appel

  if (!r.rassemblement_fini) {
    if (!continuer_rassemblement(doc, in, r)) return Halt::Stopped;
    r.rassemblement_fini = true;
    // ESPACES DE BORD, UNE SEULE FOIS -- à la transition rassemblement ->
    // repli, jamais répétée sur une reprise du repli lui-même : un bloc
    // réduit à des blancs (le retour à la ligne entre deux balises d'un
    // fichier formaté à la main) ne produit AUCUNE rangée.
    while (!r.glyphes.empty() && r.glyphes.front().ch == U' ') r.glyphes.erase(r.glyphes.begin());
    while (!r.glyphes.empty() && r.glyphes.back().ch == U' ') r.glyphes.pop_back();
    if (r.glyphes.empty()) return Halt::Done;   // NI CONTENU NI SÉPARATEUR
  }

  // UN CHANGEMENT DE LARGEUR ENTRE DEUX TENTATIVES DU MÊME BLOC (un second
  // redimensionnement pendant la même rafale) : SEUL le repli redémarre --
  // le rassemblement ne dépend pas de `cols` et reste valide tel quel.
  if (r.cols != cols) {
    r.position_repli = 0;
    b.rows.clear();
    r.cols = cols;
  }
  const uint16_t sc = (cols == 0) ? 1 : cols;  // même garde que PlainTextPage::layout()

  const std::vector<Glyph>& glyphes = r.glyphes;
  size_t& i = r.position_repli;
  while (i < glyphes.size()) {
    // REPLI GREEDY SUR LES FRONTIÈRES DE MOTS, coupe brutale si un mot seul
    // dépasse la largeur -- le mode lecture NE PERD JAMAIS DE CONTENU.
    size_t largeur = 0;
    size_t fin = i;
    size_t derniere_coupe = 0;
    while (fin < glyphes.size()) {
      const size_t w = static_cast<size_t>(glyphes[fin].width);
      if (largeur + w > sc) break;
      largeur += w;
      ++fin;
      if (fin < glyphes.size() && glyphes[fin].ch == U' ') derniere_coupe = fin;
    }
    if (fin < glyphes.size() && derniere_coupe > i) fin = derniere_coupe;
    if (fin == i) ++fin;  // un seul glyphe plus large que la rangée : il passe quand même
    b.rows.push_back(make_row(glyphes, i, fin, r.owner));
    i = fin;
    while (i < glyphes.size() && glyphes[i].ch == U' ') ++i;  // l'espace de coupure est absorbé
    in.poll();
    // `i` EST DÉJÀ À JOUR DANS `r.position_repli`, ET `b.rows` DÉJÀ POUSSÉ :
    // LE BLOC PARTIEL, PAS ESTAMPILLÉ PAR L'APPELANT, MAIS PAS PERDU NON PLUS.
    if (in.stopped()) return Halt::Stopped;
  }
  // UNE RANGÉE VIDE PAR BLOC, EN QUEUE ET NON EN TÊTE : elle appartient au
  // bloc, donc elle survit à la reconstruction sélective de cette tâche sans
  // qu'un séparateur orphelin traîne devant le premier bloc.
  b.rows.push_back(RowLine{});
  return Halt::Done;
}

Halt ReadingModeBuilder::rebuild(const dom::Document& doc, uint16_t cols, Interrupt& in,
                                 DisplayList& out) {
  // ⚠️ IL N'Y A PAS DE out.clear(). Un changement de LARGEUR n'est PAS une
  // mutation du DOM : le piloter par un vidage ferait qu'AUCUNE marque ne
  // serait périmée et que rebuild() ne produirait RIEN -- ÉCRAN BLANC AU
  // PREMIER REDIMENSIONNEMENT, en production, au J2.
  // Cas : web_paint_reading_mode_a_width_change_rebuilds_every_block
  //
  // La liste des PROPRIÉTAIRES vient de l'arbre, pas de la liste : c'est elle
  // qui décide combien de blocs existent, et dans quel ordre.
  const std::vector<dom::NodeId> proprietaires = block_owners(doc);
  out.resize_owners(proprietaires);   // aligne blocs_ sur les propriétaires

  for (size_t i = 0; i < proprietaires.size(); ++i) {
    Block& b = out.block_at(i);
    const bool premier = (i == 0);
    const bool perime = b.owner != proprietaires[i] ||
                        doc.subtree_modified(proprietaires[i]) > b.built_at_revision ||
                        b.built_at_cols != cols ||
                        b.built_at_first != premier;
    if (!perime) continue;

    // GRAIN DE L'INTERRUPTION : LA RANGÉE, plus un poll tous les kScanChunk
    // glyphes À L'INTÉRIEUR d'une rangée -- exactement les deux grains de
    // wrap_line() (page.cpp), et pour la même raison : ni le bloc seul (un
    // <pre> de 8 Mio est UN bloc) ni le glyphe seul (une page de mille <p>
    // courts) ne borne l'autre forme.
    in.poll();
    if (in.stopped()) { out.reindex(); return Halt::Stopped; }

    // REPRISE INTRA-BLOC (tour de correction 1) : si `en_cours_` porte déjà
    // CE propriétaire, une tentative précédente s'est arrêtée EN PLEIN
    // MILIEU de ce bloc précis -- on continue son état tel quel, `b.rows`
    // COMPRIS (déjà rempli des rangées de la tentative précédente). Sinon
    // (bloc neuf, ou propriétaire qui a changé entre deux tentatives), on
    // repart de zéro : nouvel état, `b.rows` vidé.
    if (!en_cours_ || en_cours_->owner != proprietaires[i]) {
      en_cours_.emplace();
      en_cours_->owner = proprietaires[i];
      en_cours_->pile.push_back(proprietaires[i]);
      b.owner = proprietaires[i];
      b.rows.clear();
    }

    if (build_block(doc, cols, premier, in, b) == Halt::Stopped) {
      // ⚠️ LE BLOC PARTIEL N'EST PAS ESTAMPILLÉ : il reste périmé, et
      // `en_cours_` porte désormais son état exact -- la PROCHAINE tentative
      // reprend depuis là, elle ne refait pas ce qui est déjà fait.
      out.reindex();
      return Halt::Stopped;
    }
    // LE BLOC EST FINI : plus rien à reprendre pour lui.
    en_cours_.reset();
    // ⚠️ LES TROIS ESTAMPILLES, ENSEMBLE. En oublier une fait boucler la
    // reconstruction à chaque tour : la ligne de flottaison n'avance jamais.
    b.built_at_revision = doc.revision();
    b.built_at_cols = cols;
    b.built_at_first = premier;
    out.note_rebuilt();
  }
  out.reindex();
  return Halt::Done;
}

}  // namespace sshos::web::paint
