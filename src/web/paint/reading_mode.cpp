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

struct Glyph {
  char32_t ch;
  int width;
  size_t offset;  // décalage OCTET dans le flux décodé
};

// RASSEMBLE LE TEXTE D'UN SOUS-ARBRE, ESPACES RÉDUITS.
//
// ⚠️ PILE EXPLICITE, JAMAIS LA PILE D'APPEL, ET C'EST UNE DÉVIATION DU CORPS DE
// LA TÂCHE 2 (constat C2 de la revue). Le corps écrivait `gather()` RÉCURSIVE,
// d'un niveau de pile par niveau d'imbrication, sans aucune borne de
// profondeur. Rien en amont ne borne la profondeur : `Loader::kMaxFileBytes`
// vaut 8 Mio et `Document::kMaxNodes` vaut 2²⁰, donc le constructeur d'arbre
// bâtit sans broncher un arbre profond de centaines de milliers de niveaux.
// MESURÉ, `ulimit -s` = 8192 : `"<html><body>" + "<b>"×45000` -- 135 018
// octets, soit 1,6 % du plafond que le chargeur accepte -- tuait le moteur en
// SIGSEGV. `apply_response()` construit un HtmlPage dès que `resp.mime` vaut
// text/html : c'était un fichier local de 135 Ko contre le processus de rendu.
//
// ⚠️ UNE PILE EXPLICITE PLUTÔT QU'UN `kMaxDepth`, ET C'EST LE POINT : un
// compteur de profondeur aurait TRONQUÉ le contenu au-delà de la borne, alors
// que « le mode lecture NE PERD JAMAIS DE CONTENU » est un invariant que ce
// fichier tient partout ailleurs (le glyphe plus large que la rangée passe
// quand même). La pile explicite ne perd rien : elle déplace le coût de la
// pile d'appel, bornée à 8 Mio par le noyau, vers le tas, déjà borné par
// `kMaxNodes`.
//
// L'ORDRE DE DOCUMENT EST CONSERVÉ AU JETON PRÈS : les enfants sont empilés
// EN ORDRE INVERSE pour être dépilés dans l'ordre du document. `enfants` est
// réutilisé d'un élément à l'autre -- une allocation par sous-arbre, pas une
// par élément.
// ⚠️ LE DÉCALAGE D'UN OCTET DE DONNÉE EST `span.begin + i`, ET CET INVARIANT
// EST CELUI DU CONSTRUCTEUR D'ARBRE : un nœud Text est bâti par append_data()
// à partir de jetons CONTIGUS, et aucune transformation (référence de
// caractère, normalisation de fin de ligne) n'existe encore -- elles arrivent
// à la tâche 5, et c'est LÀ qu'il faudra porter le décalage jeton par jeton.
// ⚠️ CE COMMENTAIRE EST UNE DETTE NOMMÉE, à relire à la tâche 5.
void gather(const dom::Document& doc, dom::NodeId racine, std::vector<Glyph>& out,
            bool& espace_en_attente, Interrupt& in) {
  std::vector<dom::NodeId> pile;
  std::vector<dom::NodeId> enfants;
  pile.push_back(racine);

  while (!pile.empty()) {
    if (in.stopped()) return;
    const dom::NodeId n = pile.back();
    pile.pop_back();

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
      for (size_t i = enfants.size(); i-- > 0;) pile.push_back(enfants[i]);
      continue;
    }
    if (*k != dom::NodeKind::Text) continue;

    const std::string_view d = *doc.data(n);
    const size_t base = doc.span(n)->begin;
    size_t p = 0;
    while (p < d.size()) {
      char32_t cp = 0;
      const size_t used = utf8_decode(d, p, cp);
      const size_t off = base + p;
      p += used;
      if (is_space(cp)) {
        // ESPACES RÉDUITS : une suite entière devient UN espace, et il porte le
        // décalage du PREMIER -- c'est ce qui garde source_at() pointé sur le
        // début de la suite plutôt qu'au milieu.
        if (!espace_en_attente && !out.empty()) {
          espace_en_attente = true;
          out.push_back(Glyph{U' ', 1, off});
        }
        continue;
      }
      espace_en_attente = false;
      if (is_control(cp)) cp = 0xFFFD;
      out.push_back(Glyph{cp, char_width(cp), off});
      // LE DÉCODAGE EST DÉJÀ UNE BOUCLE LONGUE : céder la main ici borne aussi
      // tout ce qui suit, le repli ne travaillant que sur des glyphes déjà
      // décodés. Même ruling que T7-R3 du J1.
      in.poll();
      if (in.stopped()) return;
    }
  }
}

// UN SEGMENT PAR RANGÉE À CETTE TÂCHE : il n'y a pas encore d'emphase en ligne
// (em/strong/code : tâche 8), donc pas de changement de style à l'intérieur
// d'une rangée. Le jour où il y en aura, c'est CE point qui se coupe en
// plusieurs segments -- et col_source est déjà PAR SEGMENT pour ça.
RowLine make_row(const std::vector<Glyph>& g, size_t debut, size_t fin, dom::NodeId owner) {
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

// LES PROPRIÉTAIRES DE BLOC -- §10.2, tâche 7. Les enfants DIRECTS de <body>
// qui peignent quelque chose : un Élément, et ni style, ni title, ni script
// (§10.3 -- MÊME LISTE que le saut de gather() ci-dessus, dupliquée à dessein,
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

// BÂTIT UN SEUL BLOC -- le corps par-enfant d'avant cette tâche, inchangé
// dans sa logique, déplacé ici pour que rebuild() ne le lance QUE sur les
// blocs PÉRIMÉS. `b.owner` est déjà posé par l'appelant, `b.rows` déjà vidé :
// ce corps ne fait qu'AJOUTER des rangées.
[[nodiscard]] Halt build_block(const dom::Document& doc, dom::NodeId owner, uint16_t cols,
                               bool premier, Interrupt& in, Block& b) {
  // TÂCHE 8 (la règle de l'interligne) : `premier` entre déjà dans la
  // condition de péremption de rebuild() (b.built_at_first) ; ce corps-ci ne
  // le lit pas encore -- il n'y a pas d'interligne à omettre au J2.
  (void)premier;

  // UNE LARGEUR NULLE NE DOIT NI BOUCLER NI PLANTER -- même garde-fou que
  // PlainTextPage::layout() (page.cpp:257).
  const uint16_t sc = (cols == 0) ? 1 : cols;

  std::vector<Glyph> glyphes;
  bool espace = false;
  gather(doc, owner, glyphes, espace, in);
  if (in.stopped()) return Halt::Stopped;
  // ESPACES DE BORD : un bloc réduit à des blancs -- le retour à la ligne
  // entre deux balises d'un fichier formaté à la main -- ne produit AUCUNE
  // rangée. Sans cette coupe, tout fichier .html lisible gagnerait une rangée
  // vide entre chaque paire de balises.
  while (!glyphes.empty() && glyphes.front().ch == U' ') glyphes.erase(glyphes.begin());
  while (!glyphes.empty() && glyphes.back().ch == U' ') glyphes.pop_back();
  if (glyphes.empty()) return Halt::Done;   // NI CONTENU NI SÉPARATEUR

  size_t i = 0;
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
    b.rows.push_back(make_row(glyphes, i, fin, owner));
    i = fin;
    while (i < glyphes.size() && glyphes[i].ch == U' ') ++i;  // l'espace de coupure est absorbé
    in.poll();
    if (in.stopped()) return Halt::Stopped;   // LE BLOC PARTIEL, PAS ESTAMPILLÉ PAR L'APPELANT
  }
  // UNE RANGÉE VIDE PAR BLOC, EN QUEUE ET NON EN TÊTE : elle appartient au
  // bloc, donc elle survit à la reconstruction sélective de cette tâche sans
  // qu'un séparateur orphelin traîne devant le premier bloc.
  b.rows.push_back(RowLine{});
  return Halt::Done;
}

}  // namespace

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

    b.owner = proprietaires[i];
    b.rows.clear();
    if (build_block(doc, b.owner, cols, premier, in, b) == Halt::Stopped) {
      // ⚠️ LE BLOC PARTIEL N'EST PAS ESTAMPILLÉ : il reste périmé, et la
      // reprise le refera. Estampiller ici graverait une rangée manquante
      // pour toujours.
      out.reindex();
      return Halt::Stopped;
    }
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
