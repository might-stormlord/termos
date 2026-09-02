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
bool is_space(char32_t cp) {
  return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\f' || cp == '\r';
}

// ⚠️ RECOPIÉ DE `web/html/tree_builder.cpp` (tâche 6), ET C'EST OBLIGATOIRE,
// PAS UN OUBLI D'EXTRACTION : l'original y vit dans un espace de noms ANONYME,
// donc invisible d'une autre unité de traduction, et l'EXPORTER créerait
// l'arête `web/paint -> web/html`, que `couches.py` interdit (§4.3, onzième
// arête). Trois lignes recopiées contre une arête interdite : la copie gagne.
bool is_heading(std::string_view n) {
  return n.size() == 2 && n[0] == 'h' && n[1] >= '1' && n[1] <= '6';
}

// CE QUI NE PEINT RIEN : <head> et TOUT ce qu'il contient, plus <style>,
// <title> et <textarea> où qu'ils soient.
// ⚠️ <script> N'EST PLUS ICI DEPUIS LA TÂCHE 9 : il est devenu un
// propriétaire de bloc ORDINAIRE qui gagne sa propre rangée
// « ⟨script ignoré⟩ » dans build_block(). Un <script> du <head> reste
// invisible malgré tout : block_owners() part de doc.body() et head, lui, est
// toujours écarté.
bool is_skipped_name(std::string_view n) {
  return n == "head" || n == "style" || n == "title" || n == "textarea" ||
         n == "noscript";
}

// LES ÉLÉMENTS DE BLOC -- LISTE POSITIVE, ET LE SENS DE LA LISTE EST LE
// CORRECTIF LUI-MÊME.
//
// ⚠️ CE QUI ÉTAIT ÉCRIT ICI FAISAIT DISPARAÎTRE DES MOTS. La rédaction
// précédente était une liste positive d'ÉLÉMENTS EN LIGNE -- quinze noms,
// `a em i strong b code kbd samp span br img meta link base wbr` -- et
// `is_block_name()` valait « ni en ligne ni écarté ». Donc `cite`, `small`,
// `sup`, `sub`, `mark`, `abbr`, `q`, `u`, `s`, `del`, `ins`, `var`, `time`,
// `dfn`, `label`, `button`, `bdi`, `bdo`, `ruby`, `tt`, `big`, `font` -- du
// contenu de phrase parfaitement ordinaire -- devenaient des BLOCS : leur
// texte était RETIRÉ de la phrase et réémis en paragraphe orphelin plus bas.
// `<p>Voir <cite>Le Monde</cite> du 3 mai.</p>` rendait « Voir du 3 mai. »
// puis, deux rangées plus bas, « Le Monde ». La phrase reste GRAMMATICALE :
// rien, à l'écran, ne signale au lecteur qu'un mot a été retiré. Pour un mode
// lecture dont la raison d'être est de restituer un document, c'est pire
// qu'un plantage -- un plantage se voit.
//
// ⚠️ LA CORRECTION N'EST PAS « AJOUTER LES DOUZE NOMS QUI MANQUAIENT », C'EST
// LE SENS DU PRÉDICAT. Le HTML a une liste FERMÉE d'éléments de bloc et une
// liste OUVERTE de tout le reste ; un prédicat qui énumère la liste ouverte se
// trompe à chaque élément qu'on n'a pas pensé à écrire, et se trompe DU CÔTÉ
// QUI PERD DU CONTENU. Énumérer la liste FERMÉE fait tomber l'inconnu du côté
// EN LIGNE : le texte d'un `<mon-composant>` reste dans sa phrase, à sa place,
// dans l'ordre du document. C'est aussi ce que le §7.4 règle 5 de la spec
// appelle « conteneur transparent », et ce que la fixture
// vectors/lecture/emphase.html écrit en toutes lettres (« Un element inconnu
// est un conteneur transparent. »).
//
// ⚠️ ET CETTE LISTE EST AUSSI CELLE QUI ROMPT UNE COURSE. Une fonction
// `rompt_une_course()` vivait ici, sous-ensemble strict de `is_block_name()`,
// pour qu'un tag INCONNU gagne sa propre rangée SANS scinder le paragraphe
// qui l'entoure -- un rustinage du défaut ci-dessus, dont la seule conséquence
// observable était de peindre le contenu HORS DE SON ORDRE. Elle a disparu :
// bloc et rupteur de course sont désormais LE MÊME prédicat, et l'inconnu
// n'est ni l'un ni l'autre.
bool is_block_name(std::string_view n) {
  // TRIÉE : la recherche est dichotomique, et le tri est vérifié par
  // web_paint_reading_mode_the_block_table_is_sorted -- un tableau désordonné
  // rendrait `binary_search` FAUX EN SILENCE après la rupture.
  static constexpr std::string_view kBlocs[] = {
      "address", "article",   "aside",    "blockquote", "body",     "caption",
      "center",  "col",       "colgroup", "dd",         "details",  "dialog",
      "dir",     "div",       "dl",       "dt",         "fieldset", "figcaption",
      "figure",  "footer",    "form",     "frame",      "frameset", "h1",
      "h2",      "h3",        "h4",       "h5",         "h6",       "header",
      "hgroup",  "hr",        "html",     "legend",     "li",       "main",
      "menu",    "nav",       "noframes", "ol",         "optgroup", "option",
      "p",       "plaintext", "pre",      "script",     "section",  "summary",
      "table",   "tbody",     "td",       "tfoot",      "th",       "thead",
      "tr",      "ul",        "xmp"};
  return std::binary_search(std::begin(kBlocs), std::end(kBlocs), n);
}

bool is_list(std::string_view n) { return n == "ul" || n == "ol"; }

// ⚠️ IL N'Y A PLUS DE `is_inline_name()`, ET C'EST LE COMPILATEUR QUI L'A
// TRANCHÉ : « en ligne » vaut désormais « ni bloc, ni écarté », lu aux deux
// seuls endroits qui en ont besoin (continuer_rassemblement() et
// block_owners()). L'écrire quand même donnait une fonction SANS APPELANT --
// le défaut signature de ce dépôt, vu vingt-quatre fois -- et `-Werror=
// unused-function` l'a refusée sur-le-champ.

// LES QUATRE ATTRIBUTS EN LIGNE du §10.3, et rien d'autre.
uint16_t inline_attr(std::string_view n) {
  if (n == "em" || n == "i") return sshos::attr::Italic;
  if (n == "strong" || n == "b") return sshos::attr::Bold;
  if (n == "code" || n == "kbd" || n == "samp") return sshos::attr::Reverse;
  return 0;
}

}  // namespace

// LES SEGMENTS SE FERMENT SUR UN CHANGEMENT DE STYLE OU DE NŒUD, jamais sur un
// nombre de caractères : c'est ce qui garde Segment::node utilisable par
// node_at() et par link_at() (tâche 11). Une décoration (indent, préfixe,
// marqueur, filet) porte toujours (Style{}, kNullNode) et `kNoSource` : elle
// ne peut donc jamais se fondre dans un segment de contenu réel, qui porte
// toujours un nœud valide.
void ReadingModeBuilder::push_glyph(RowLine& row, const Glyph& g) {
  if (row.segments.empty() || !(row.segments.back().style == g.style) ||
      !(row.segments.back().node == g.node)) {
    row.segments.push_back(Segment{"", g.style, {}, g.node});
  }
  Segment& s = row.segments.back();
  s.text += encode_utf8(g.ch);
  // UNE ENTRÉE PAR COLONNE RÉELLEMENT PEINTE : un glyphe pleine chasse en pose
  // deux, une marque combinante (width == 0) n'en pose aucune -- elle reste
  // dans le texte du segment sans consommer de colonne, exactement le
  // contrat de PlainTextPage::Row::col_offset (page.cpp).
  for (int i = 0; i < g.width; ++i) s.col_source.push_back(g.offset);
}

void ReadingModeBuilder::push_deco(RowLine& row, char32_t cp) {
  Glyph g;
  g.ch = cp;
  g.width = char_width(cp);
  g.offset = kNoSource;
  g.style = sshos::Style{};
  g.node = dom::kNullNode;
  push_glyph(row, g);
}

// ⚠️ IL N'Y A PLUS DE `push_deco_str()`, ET C'EST `atteignabilite.py` QUI L'A
// TRANCHÉ. Le budget de décoration de `make_row()` doit s'arrêter GLYPHE PAR
// GLYPHE ; une fonction qui pose une chaîne entière ne peut pas le porter, et
// la garder « au cas où » aurait été la quinzième méthode née sans appelant de
// ce dépôt -- que le compilateur ne voit pas sur un membre de classe.
// LA RETRAIT SUSPENDU : le marqueur ne va que sur la PREMIÈRE rangée du bloc ;
// les suivantes reçoivent sa largeur EN ESPACES -- sans lui, la continuation
// revient sous l'indentation nue et la puce ne veut plus rien dire.
// L'indentation et le préfixe de citation, eux, sont posés sur CHAQUE rangée.
RowLine ReadingModeBuilder::make_row(const BlockContext& ctx, bool premiere, uint16_t cols,
                                     const std::vector<Glyph>& glyphes, size_t debut,
                                     size_t fin) {
  RowLine row;
  // LE BUDGET DE DÉCORATION : `cols - 1` colonnes AU PLUS, pour que le contenu
  // en garde toujours une. Voir la déclaration (reading_mode.hpp) pour le
  // contenu INVISIBLE que son absence produisait sous 5 colonnes.
  const size_t budget = cols > 1 ? static_cast<size_t>(cols) - 1 : 0;
  size_t posees = 0;
  const auto deco = [&](char32_t cp) {
    const int w = char_width(cp);
    const size_t l = w < 0 ? 0 : static_cast<size_t>(w);
    if (posees + l > budget) return false;
    push_deco(row, cp);
    posees += l;
    return true;
  };
  const auto deco_str = [&](const std::string& t) {
    size_t p = 0;
    while (p < t.size()) {
      char32_t cp = 0;
      p += utf8_decode(t, p, cp);
      if (!deco(cp)) return;
    }
  };
  for (uint16_t i = 0; i < ctx.indent; ++i) {
    if (!deco(U' ')) break;
  }
  deco_str(ctx.prefix);
  if (!ctx.marker.empty()) {
    if (premiere) {
      deco_str(ctx.marker);
    } else {
      const int large = sshos::text_cells(ctx.marker);
      for (int i = 0; i < large; ++i) {
        if (!deco(U' ')) break;
      }
    }
  }
  for (size_t i = debut; i < fin; ++i) {
    if (glyphes[i].hard_break) continue;  // ne devrait pas arriver : garde de securite
    push_glyph(row, glyphes[i]);
  }
  return row;
}

// ⚠️ AUCUN REPLI ASCII, ET C'EST UNE DÉCISION -- DÉCLARÉE ICI PARCE QU'ELLE
// NE L'ÉTAIT NULLE PART DANS `src/`. Les quatre décorations du mode lecture
// sont en Unicode dur : le filet `U+2500` (ici et sous h1/h2), la gouttière
// `U+2502` de `<blockquote>` et la puce `U+2022` de `<li>` (appliquer_self).
// `grep -rn ASCII src/web/paint/ src/web/engine/` ne rendait RIEN : la
// décision vivait dans le plan et dans progress.md, donc invisible à qui lit
// le code. Elle reste JUSTE -- il n'y a aucun `profile` dans `src/web/`, et
// `Viewport` ne porte ni `utf8` ni `Border` -- mais un terminal qui ne sait
// pas les dessiner rendra des tofus, et c'est ASSUMÉ au J2. Les trois sites
// à changer le jour où un repli existera sont ceux nommés ci-dessus, et
// AUCUN AUTRE.
RowLine ReadingModeBuilder::make_rule_row(const BlockContext& ctx, bool premiere, uint16_t cols) {
  RowLine row = make_row(ctx, premiere, cols, std::vector<Glyph>{}, 0, 0);
  const uint16_t sc = (cols == 0) ? 1 : cols;
  const auto marqueur_l = static_cast<uint16_t>(sshos::text_cells(ctx.marker));
  const auto prefixe_l = static_cast<uint16_t>(sshos::text_cells(ctx.prefix));
  const auto deco_l = static_cast<uint16_t>(ctx.indent + prefixe_l + marqueur_l);
  // MÊME `large` QUE continuer_repli() : le filet occupe la largeur de
  // CONTENU, pas la rangée entière -- il ne perce donc plus la gouttière
  // d'une citation.
  const uint16_t large = (sc > deco_l) ? static_cast<uint16_t>(sc - deco_l) : uint16_t(1);
  for (uint16_t x = 0; x < large; ++x) push_deco(row, U'\u2500');
  return row;
}

// VRAI ssi `n` porte, SOUS LUI, au moins un élément de bloc atteignable SANS
// TRAVERSER un autre bloc -- c'est-à-dire exactement la frontière à laquelle
// `continuer_rassemblement()` s'arrête.
//
// ⚠️ « SOUS LUI », PAS « ENFANT DIRECT », ET C'ÉTAIT LE SECOND CRITICAL. La
// rédaction précédente ne regardait QUE les enfants directs, avec un
// commentaire qui l'assumait (« un bloc niché plus profond, sous un habillage
// en ligne, ne rend pas `n` mixte »). Or `block_owners()`, lui, DESCEND dans
// tout élément non écarté à n'importe quelle profondeur et y scinde des
// courses. Les deux règles se contredisaient dès qu'un élément EN LIGNE
// contenait un bloc ET du texte nu :
//   `<div><span>hello<p>world</p>bye</span></div>`
// le `<div>` était jugé PUR (son seul enfant direct est un `<span>`), donc il
// semait ses enfants et rassemblait « hello »+« bye » -- pendant que
// `block_owners()` avait DÉJÀ enregistré ces deux courses séparément. Rendu :
// « hellobye » / « hello » / « world » / « bye » -- le texte peint DEUX FOIS
// et dans le mauvais ordre, `text_in_range()` compris. C'est MOT POUR MOT le
// défaut que le commit 223ef50 croyait avoir fermé, reproduit un cran plus
// bas ; et la forme la plus courante qui le déclenche est le lien-carte
// HTML5, `<a href>` autour d'un titre et d'un résumé.
//
// ⚠️ MÉMOÏSÉ EN UNE PASSE, ET C'EST UNE BORNE DE COÛT, PAS UNE COQUETTERIE.
// Évaluée à la demande, cette question coûte O(sous-arbre) et serait posée une
// fois par nœud : O(n x profondeur) au mieux, quadratique sur une chaîne
// d'habillages en ligne. `calculer_contient_bloc()` la répond pour TOUS les
// nœuds en deux passes linéaires, au début de chaque rebuild() -- le même
// ordre de grandeur que `block_owners()`, qui parcourt déjà tout le document.
// Corriger un défaut en déplaçant un quadratique ailleurs est exactement ce
// que ce jalon a déjà fait une fois (voir TreeBuilder::kMaxProfondeur).
bool ReadingModeBuilder::contient_un_bloc(dom::NodeId n) const {
  return n.index < contient_bloc_.size() && contient_bloc_[n.index] != 0;
}

// LA PASSE, ITÉRATIVE ET EN DEUX TEMPS. Le premier temps range les nœuds dans
// un ordre où tout parent précède ses enfants ; le second les agrège À
// L'ENVERS, donc chaque enfant est résolu avant son parent. Jamais de
// récursion : un document de 2^20 nœuds imbriqués déborderait la pile d'appel.
void ReadingModeBuilder::calculer_contient_bloc(const dom::Document& doc) {
  std::vector<dom::NodeId> ordre;
  size_t max_index = 0;
  std::vector<dom::NodeId> pile{doc.root()};
  while (!pile.empty()) {
    const dom::NodeId n = pile.back();
    pile.pop_back();
    ordre.push_back(n);
    if (n.index > max_index) max_index = n.index;
    for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
      pile.push_back(*c);
    }
  }
  contient_bloc_.assign(max_index + 1, 0);
  for (size_t i = ordre.size(); i > 0; --i) {
    const dom::NodeId n = ordre[i - 1];
    bool a = false;
    for (std::optional<dom::NodeId> c = doc.first_child(n); c && !a; c = doc.next_sibling(*c)) {
      if (doc.kind(*c) != dom::NodeKind::Element) continue;
      const std::optional<std::string_view> nom = doc.local_name(*c);
      if (!nom || is_skipped_name(*nom)) continue;
      a = is_block_name(*nom) || contient_un_bloc(*c);
    }
    contient_bloc_[n.index] = a ? uint8_t(1) : uint8_t(0);
  }
}

namespace {
// VRAI ssi le nœud Texte `n` ne porte QUE du blanc -- donc rien à peindre.
bool est_blanc_pur(const dom::Document& doc, dom::NodeId n) {
  const std::optional<std::string_view> d = doc.data(n);
  if (!d) return false;
  for (const char c : *d) {
    if (!is_space(static_cast<unsigned char>(c))) return false;
  }
  return true;
}

// VRAI ssi `n` est le PREMIER enfant FILTRÉ de son parent -- Comment,
// DocumentType, éléments `is_skipped_name` ET NŒUDS DE BLANC PUR écartés :
// sans ce filtre, un commentaire égaré (ou une indentation) avant le premier
// texte fait manquer la délégation de contexte de context_of().
//
// ⚠️ LE BLANC PUR A ÉTÉ AJOUTÉ PAR LA VAGUE DE CORRECTION FINALE, ET IL
// COUVRE LA FORME DE LISTE LA PLUS COURANTE QUI SOIT. Dans du HTML INDENTÉ --
// la sortie de tout générateur Markdown, et tout fichier écrit à la main --
// le premier enfant d'un `<li>` est le `"\n  "` qui précède son contenu. La
// chaîne de délégation lui remettait donc le marqueur, et la rangée de
// marqueur seul le peignait tout court :
//     <ul>\n  <li>\n    <p>Alpha</p>\n  </li>\n</ul>
// rendait « • » / ligne vide / «   Alpha » au lieu de « • Alpha ». La même
// liste COLLÉE était correcte -- et c'est exactement la forme collée
// qu'utilisaient les trois cas ajoutés à la tâche 12 et le §4 de
// verif_navigateur.py. La forme indentée n'était couverte nulle part.
// Cas : web_paint_reading_mode_an_indented_list_keeps_its_bullet_on_the_text.
bool est_premier_enfant_filtre(const dom::Document& doc, dom::NodeId n) {
  const std::optional<dom::NodeId> parent = doc.parent(n);
  if (!parent) return true;
  for (std::optional<dom::NodeId> c = doc.first_child(*parent); c; c = doc.next_sibling(*c)) {
    const std::optional<dom::NodeKind> k = doc.kind(*c);
    if (!k || *k == dom::NodeKind::Comment || *k == dom::NodeKind::DocumentType) continue;
    if (*k == dom::NodeKind::Element) {
      const std::optional<std::string_view> nom = doc.local_name(*c);
      if (nom && is_skipped_name(*nom)) continue;
    }
    // ⚠️ SANS EXCEPTION POUR `n` LUI-MÊME : un nœud de blanc pur n'est PAS le
    // premier enfant filtré, même quand c'est lui qu'on interroge. C'est
    // exactement la question posée -- « ce propriétaire doit-il recevoir le
    // marqueur du <li> ? » -- et la réponse est non.
    if (*k == dom::NodeKind::Text && est_blanc_pur(doc, *c)) continue;
    return *c == n;   // le premier enfant filtré rencontré : c'est lui, ou ce n'est pas n
  }
  return false;   // n n'a ete trouve parmi aucun enfant filtre (ne devrait pas arriver)
}
}  // namespace

namespace {
// UNE ENTRÉE DE PILE PORTANT SA DÉCISION D'ENREGISTREMENT, DÉCIDÉE PAR LE
// PARENT (tour de correction 1). Un enfant de bloc s'enregistre TOUJOURS ;
// un membre de COURSE (texte nu ou élément en ligne, dans un conteneur
// MIXTE) ne s'enregistre QUE s'il est le PREMIER de sa course -- les
// suivants sont déjà couverts par lui (continuer_rassemblement() les
// rassemble en marchant les frères, voir build_block()).
struct AEmpiler {
  dom::NodeId id;
  bool enregistrer;
};
}  // namespace

// LES PROPRIÉTAIRES DE BLOC, PILE EXPLICITE, JAMAIS UNE RÉCURSION -- un
// document hostile de 2^20 <div> imbriqués (kMaxNodes) déborderait la pile
// d'appel. `body` LUI-MÊME EST TOUJOURS PROPRIÉTAIRE, EN TÊTE : c'est lui qui
// porte le texte nu d'un document sans balise, et le contenu en ligne
// directement sous lui quand aucun enfant de bloc ne l'encadre.
//
// ⚠️ ORDRE DE DOCUMENT, DIT UNE FOIS. En dépilant `n`, on l'ENREGISTRE
// D'ABORD (s'il le doit), PUIS on empile SES enfants EN ORDRE INVERSE pour
// les dépiler dans l'ordre du document. Une première rédaction de cette
// tâche empilait le résultat pendant l'ÉNUMÉRATION des enfants d'un nœud,
// dans le MÊME ordre inversé que la pile elle-même -- ce qui donne l'ordre du
// document À L'INTÉRIEUR d'un même niveau, mais rend les FRÈRES eux-mêmes en
// ordre INVERSE dès qu'aucun d'eux n'a de descendant de bloc (le cas le plus
// courant : `<h1>…</h1><p>…</p>` en ressortait `<p>` avant `<h1>`, prouvé par
// une simulation Python avant d'écrire une ligne de C++). Enregistrer au
// dépilement, jamais à l'empilement, est la forme qui ne s'inverse jamais.
//
// ⚠️ ON DESCEND DANS TOUT ÉLÉMENT NON ÉCARTÉ, BLOC OU EN LIGNE : un bloc peut
// être niché sous un habillage en ligne mal formé (`<em><div>…</div></em>`),
// et seul le walk_inline() de gather() s'arrête à la frontière de bloc -- ici,
// on cherche TOUS les blocs, à quelque profondeur que ce soit.
//
// ⚠️ LES CONTENEURS MIXTES SE SCINDENT EN COURSES.
// Un `<p>texte</p>` ordinaire (rien de bloc sous lui) reste UN SEUL
// propriétaire : aucun texte n'y est empilé séparément. Mais
// `<body>hello<p>world</p>bye</body>` est MIXTE -- sans ce traitement,
// `<body>`, toujours propriétaire et toujours en tête, rassemblait TOUT son
// contenu en ligne, « hello » ET « bye » CONCATÉNÉS SANS SÉPARATEUR et
// affichés AVANT `<p>world</p>` : « hellobye » / « world ».
//
// ⚠️ TROIS SORTES D'ENFANT, ET LA TROISIÈME EST LE CORRECTIF DU SECOND
// CRITICAL. (1) un BLOC s'enregistre et ROMPT la course ; (2) un HABILLAGE EN
// LIGNE QUI CONTIENT UN BLOC (`<span>hello<p>x</p>bye</span>`,
// `<a href>titre<h2>…</h2>suite</a>`) est TRANSPARENT : il ne s'enregistre
// PAS -- ce sont ses propres courses intérieures qui le feront -- et il rompt
// la course de ses frères, exactement comme le bloc qu'il porte ; (3) tout le
// reste est membre de course, et n'enregistre que s'il en est le PREMIER.
// Sans (3) distinct de (2), l'habillage était enregistré COMME course ET
// scindé en courses intérieures : son texte était rassemblé deux fois.
std::vector<dom::NodeId> ReadingModeBuilder::block_owners(const dom::Document& doc) {
  std::vector<dom::NodeId> out;
  const dom::NodeId body = doc.body();
  if (!body.valid()) return out;
  std::vector<AEmpiler> pile{{body, false}};
  while (!pile.empty()) {
    const AEmpiler cour = pile.back();
    pile.pop_back();
    const dom::NodeId n = cour.id;
    if (n != body && cour.enregistrer) out.push_back(n);

    // RIEN DE BLOC LÀ-DESSOUS : ce nœud est un conteneur PUR, son contenu est
    // entièrement rassemblé par LUI (cas (a) de build_block()) ou par la
    // course dont il est membre. Descendre n'y trouverait aucun propriétaire
    // de plus -- et s'en abstenir borne le parcours.
    if (!contient_un_bloc(n)) continue;

    bool dans_course = false;
    std::vector<AEmpiler> a_empiler;
    for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
      const std::optional<dom::NodeKind> k = doc.kind(*c);
      if (!k || *k == dom::NodeKind::Comment || *k == dom::NodeKind::DocumentType) continue;
      if (*k == dom::NodeKind::Element) {
        const std::optional<std::string_view> nom = doc.local_name(*c);
        if (nom && is_skipped_name(*nom)) continue;
        if (nom && is_block_name(*nom)) {                  // (1) bloc
          a_empiler.push_back({*c, true});
          dans_course = false;
          continue;
        }
        if (contient_un_bloc(*c)) {                        // (2) habillage transparent
          a_empiler.push_back({*c, false});
          dans_course = false;
          continue;
        }
      }
      a_empiler.push_back({*c, !dans_course});             // (3) membre de course
      dans_course = true;
    }
    for (size_t i = a_empiler.size(); i > 0; --i) pile.push_back(a_empiler[i - 1]);
  }
  out.insert(out.begin(), body);
  return out;
}

// LA CONTRIBUTION PROPRE D'UN NŒUD À SON CONTEXTE -- tout ce que la remontée
// d'ancêtres ne peut PAS donner parce que ça ne vaut que pour le nœud
// lui-même : le gras et le filet d'un titre, le verbatim de `<pre>`, le filet
// plein de `<hr>`, l'état de conteneur de liste, le marqueur d'un `<li>`, le
// retrait et le préfixe d'un `<blockquote>`.
//
// ⚠️ ELLE S'APPLIQUE DU SOMMET DE LA CHAÎNE DE DÉLÉGATION VERS LE
// PROPRIÉTAIRE, jamais l'inverse : `ctx.prefix` s'allonge PAR LA QUEUE, et le
// préfixe de citation le plus INTÉRIEUR doit finir en queue -- la remontée
// d'ancêtres, elle, préfixe PAR LA TÊTE (voir context_of()).
uint32_t ReadingModeBuilder::rang_du_li(const dom::Document& doc, dom::NodeId li,
                                       dom::NodeId ol) {
  if (!(rang_ol_ == ol)) {
    rangs_.clear();
    uint32_t k = 0;
    for (std::optional<dom::NodeId> c = doc.first_child(ol); c; c = doc.next_sibling(*c)) {
      ++rang_pas_;
      if (doc.kind(*c) == dom::NodeKind::Element && doc.local_name(*c) &&
          *doc.local_name(*c) == "li") {
        rangs_[c->index] = ++k;
      }
    }
    rang_ol_ = ol;
  }
  const auto it = rangs_.find(li.index);
  return it == rangs_.end() ? 1u : it->second;
}

void ReadingModeBuilder::appliquer_self(const dom::Document& doc, dom::NodeId n,
                                        BlockContext& ctx) {
  const std::string_view nom = doc.local_name(n).value_or(std::string_view{});

  if (is_heading(nom)) {
    ctx.attrs |= sshos::attr::Bold;
    ctx.rule_under = (nom == "h1" || nom == "h2");
  }
  if (nom == "pre") ctx.pre = true;
  if (nom == "hr") ctx.fill_rule = true;
  if (is_list(nom)) {
    ctx.is_list_container = true;
    // TOUR DE CORRECTION 1 DE LA TÂCHE 8 (minor) : une liste SANS AUCUN <li>
    // ne doit pas réclamer la quatrième clause de l'interligne -- voir
    // BlockContext::list_has_items (reading_mode.hpp).
    for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
      if (doc.kind(*c) == dom::NodeKind::Element && doc.local_name(*c) &&
          *doc.local_name(*c) == "li") {
        ctx.list_has_items = true;
        break;
      }
    }
  }

  // LE MARQUEUR D'UN <li> : « • » sous ul, « N. » sous ol, N compté parmi les
  // <li> FRÈRES. Le compte se refait à chaque reconstruction plutôt que
  // d'être gardé : un compteur mémorisé serait un second état à invalider.
  if (nom == "li") {
    const std::optional<dom::NodeId> parent = doc.parent(n);
    const bool ordonnee =
        parent && doc.local_name(*parent) && *doc.local_name(*parent) == "ol";
    if (ordonnee) {
      ctx.marker = std::to_string(rang_du_li(doc, n, *parent)) + ". ";
    } else {
      ctx.marker = "\xe2\x80\xa2 ";  // U+2022 BULLET, espace
    }
  }

  if (nom == "blockquote") {
    ctx.indent = static_cast<uint16_t>(ctx.indent + 2);
    ctx.prefix += "\xe2\x94\x82 ";
  }
}

// LE CONTEXTE HÉRITÉ D'UN BLOC.
//
// ⚠️ L'INDENTATION DE LISTE COMPTE LES <li> ANCÊTRES, JAMAIS LES <ul>/<ol>
// ANCÊTRES. Une première rédaction (recopiée du brief de la tâche 8) comptait
// chaque ancêtre `is_list()` : elle donnait un retrait de 2 à un <li> de
// PREMIER niveau, directement sous son <ul> -- faux, prouvé par
// web_paint_reading_mode_a_list_hangs_its_continuation_rows, qui attend
// « • alpha », SANS ESPACE EN TÊTE. Le retrait visuel d'un niveau 1 vient
// ENTIÈREMENT de son propre marqueur ; ce n'est qu'un niveau d'imbrication
// PLUS PROFOND -- un <li> sous un <li> -- qui doit pousser de 2 de plus.
//
// ⚠️ LA CHAÎNE DE DÉLÉGATION (tâche 8, tour de correction 1 ; GÉNÉRALISÉE À LA
// TÂCHE 12). Un `<li>` ou un titre MIXTE -- au moins un enfant direct qui
// rompt une course -- ne produit AUCUNE rangée lui-même (case (b) de
// build_block()) : son « self-check » (le marqueur d'une puce, le gras et le
// filet d'un titre) n'a alors AUCUN équivalent dans la remontée d'ancêtres
// ci-dessous, et disparaîtrait avec lui. Il le DÉLÈGUE donc à son PREMIER
// enfant filtré, qui, lui, a une entrée à soi. Le parent, en échange, ne le
// GARDE PAS -- sans ce transfert, la puce serait comptée deux fois le jour où
// un `<li>` mixte produit quand même une rangée (c'est exactement ce que
// build_block() fait désormais pour un marqueur sans contenu).
//
// ⚠️ LA TÂCHE 8 NE DÉLÉGUAIT QU'À UN PROPRIÉTAIRE DE COURSE (nœud Texte ou
// élément EN LIGNE), ET TROIS FORMES DE LISTE PERDAIENT SILENCIEUSEMENT LEUR
// PUCE : `<li><pre>code</pre></li>`, `<li><h1>…</h1></li>`, et le `<li>`
// extérieur d'une liste imbriquée SANS TEXTE NU DEVANT
// (`<li><ul>…</ul></li>`) -- le premier enfant filtré y est un BLOC, jamais
// une course, et rien ne déclenchait la délégation. Le critère de fin écrit du
// jalon est « un .html local se lit : titres, paragraphes, LISTES » : une
// liste sans puce en est un échec, pas un point de style. Cas :
// web_paint_reading_mode_a_list_item_holding_only_a_pre_keeps_its_bullet,
// …_only_a_heading_keeps_its_bullet, …_an_outer_list_item_without_bare_text…
//
// La chaîne est donc bâtie SANS regarder la nature de l'enfant, et les
// contributions propres de ses membres se CUMULENT (`appliquer_self`
// ci-dessus) : `<li><pre>` garde le verbatim de `<pre>` ET reçoit la puce du
// `<li>`. Elle est courte par construction -- son maillon exige un parent
// `<li>` ou titre, et l'analyseur HTML ferme un `<li>` ouvert sur un `<li>`
// comme un titre ouvert sur un titre : deux maillons en pratique, jamais une
// profondeur de document.
//
// ⚠️ `<ul>`/`<ol>`/`<blockquote>`/`<pre>` NE DÉLÈGUENT PAS, ET C'EST DÉLIBÉRÉ :
//  - `<ul>`/`<ol>` : leur entrée PROPRE n'est JAMAIS dead-weight -- la
//    quatrième clause de l'interligne (`is_list_container && list_has_items`)
//    lui donne déjà sa rangée séparatrice. Déléguer EN PLUS à la première
//    course (souvent un simple texte d'espacement entre `<ul>` et son premier
//    `<li>`, dans n'importe quel HTML formaté à la main) donnait DEUX rangées
//    vides au lieu d'une -- trouvé en instrumentant rebuild(), pas en le
//    devinant.
//  - `<blockquote>`/`<pre>` : leur contribution (retrait+préfixe, verbatim) a
//    DÉJÀ un équivalent dans la remontée d'ancêtres ci-dessous, qui s'applique
//    aussi bien à un enfant direct qu'à un descendant plus profond.
BlockContext ReadingModeBuilder::context_of(const dom::Document& doc, dom::NodeId owner,
                                            bool premier) {
  // LA CHAÎNE : `owner`, puis chaque ancêtre qui lui délègue son self-check.
  // La boucle s'arrête au premier maillon manquant -- parent absent, parent
  // qui n'est ni `<li>` ni titre, parent PUR (il produit sa propre rangée,
  // donc il garde son self-check), ou enfant qui n'est pas le PREMIER filtré
  // (une course SUIVANTE ne porte pas une seconde fois le marqueur : il n'y
  // en a qu'un par `<li>`).
  // ⚠️ ELLE TRAVERSE LES HABILLAGES EN LIGNE, DEPUIS LA VAGUE DE CORRECTION
  // FINALE. Un `<li><span><p>x</p></span></li>` place le propriétaire réel
  // sous un `<span>` : la chaîne s'arrêtait là et la puce disparaissait. Un
  // habillage en ligne n'a AUCUNE contribution propre (`appliquer_self` ne le
  // reconnaît pas), le traverser est donc gratuit ET nécessaire.
  std::vector<dom::NodeId> chaine{owner};
  for (;;) {
    const std::optional<dom::NodeId> parent = doc.parent(chaine.back());
    if (!parent) break;
    const std::optional<std::string_view> np = doc.local_name(*parent);
    if (!np || is_skipped_name(*np)) break;
    if (!est_premier_enfant_filtre(doc, chaine.back())) break;
    if (!is_block_name(*np)) { chaine.push_back(*parent); continue; }
    if (!(*np == "li" || is_heading(*np))) break;
    if (!contient_un_bloc(*parent)) break;
    chaine.push_back(*parent);
  }
  const dom::NodeId sommet = chaine.back();

  // LE TRANSFERT : si `owner` DÉLÈGUE lui-même (il est un `<li>` ou un titre
  // MIXTE), il ne garde PAS son self-check -- c'est son premier enfant filtré
  // qui le porte, et le porter aux deux endroits doublerait la puce.
  const std::string_view nom_owner = doc.local_name(owner).value_or(std::string_view{});
  const bool owner_delegue =
      (nom_owner == "li" || is_heading(nom_owner)) && contient_un_bloc(owner);

  BlockContext ctx;
  for (size_t i = chaine.size(); i > 0; --i) {
    const dom::NodeId n = chaine[i - 1];
    if (n == owner && owner_delegue) continue;
    appliquer_self(doc, n, ctx);
  }

  // LES ATTRIBUTS EN LIGNE HÉRITÉS -- REMONTÉE DEPUIS `owner`, ARRÊTÉE À LA
  // PREMIÈRE FRONTIÈRE DE BLOC.
  //
  // ⚠️ ELLE EXISTE PARCE QUE LE CORRECTIF DU SECOND CRITICAL DÉPLACE LES
  // PROPRIÉTAIRES DE COURSE SOUS LEUR HABILLAGE. Dans
  // `<em>hello<p>x</p>bye</em>`, « hello » est désormais un propriétaire à
  // lui seul, sous le `<em>` -- et `continuer_rassemblement()`, qui accumule
  // le style EN DESCENDANT, part de « hello » et n'a donc jamais vu le `<em>`.
  // Sans cette remontée, la correction de l'ORDRE aurait coûté le STYLE :
  // un texte qui perd son italique est un défaut plus discret que le même
  // texte peint deux fois, pas un défaut moindre. La remontée s'arrête au
  // premier bloc, ce qui est EXACTEMENT ce que la descente aurait accumulé.
  for (std::optional<dom::NodeId> a = doc.parent(owner); a; a = doc.parent(*a)) {
    const std::optional<std::string_view> an = doc.local_name(*a);
    if (!an || is_skipped_name(*an) || is_block_name(*an)) break;
    ctx.attrs = static_cast<uint16_t>(ctx.attrs | inline_attr(*an));
    if (*an == "a" && doc.attr(*a, "href")) {
      ctx.attrs = static_cast<uint16_t>(ctx.attrs | sshos::attr::Underline);
    }
  }

  // LE RETRAIT ET LE PRÉFIXE, PAR REMONTÉE À PARTIR DU SOMMET DE LA CHAÎNE --
  // jamais à partir d'`owner` : les maillons intermédiaires ont déjà donné
  // leur contribution PROPRE ci-dessus, et les recompter ici ajouterait au
  // `<pre>` d'un `<li>` le retrait de 2 de ce `<li>` EN PLUS de sa puce,
  // alors que « le retrait visuel d'un niveau 1 vient entièrement de son
  // propre marqueur ». La remontée s'arrête à <body>.
  bool dans_li = false;
  for (std::optional<dom::NodeId> a = doc.parent(sommet); a; a = doc.parent(*a)) {
    const std::optional<std::string_view> an = doc.local_name(*a);
    if (!an) break;
    if (*an == "body" || *an == "html") break;
    if (*an == "li") {
      dans_li = true;
      ctx.indent = static_cast<uint16_t>(ctx.indent + 2);
    }
    if (*an == "blockquote") {
      ctx.indent = static_cast<uint16_t>(ctx.indent + 2);
      ctx.prefix = "\xe2\x94\x82 " + ctx.prefix;  // U+2502, prefixe le plus EXTERIEUR en tete
    }
    // TOUR DE CORRECTION 1 DE LA TÂCHE 8 : un propriétaire de COURSE (texte nu
    // ou élément en ligne) n'est jamais nommé "pre" lui-même -- mais si son
    // ANCÊTRE l'est (`<pre>texte<div>x</div>encore</pre>`, rare et non testé
    // mais possible), le contenu doit rester verbatim. Sans cette ligne, la
    // course hériterait de la prose (espaces réduits) au lieu du verbatim.
    if (*an == "pre") ctx.pre = true;
  }

  // LA RÈGLE DE L'INTERLIGNE, TROIS CLAUSES ICI (la quatrième se décide dans
  // build_block(), une fois le nombre de rangées connu), ET ELLE SE LIT SUR LE
  // SOMMET, jamais sur `owner` : c'est le sommet qui occupe la position dans
  // la fratrie de blocs.
  //   (1) positionnelle -- jamais devant le premier bloc du document ;
  //   (2) un <li> ne porte jamais d'interligne, il s'enchaîne à son frère ;
  //   (3) une liste imbriquée n'ouvre pas de ligne blanche EN PLEIN MILIEU
  //       d'une autre liste -- seule une liste de PREMIER niveau (pas
  //       `dans_li`) reçoit l'interligne qui la sépare de ce qui précède.
  const std::string_view nom_sommet = doc.local_name(sommet).value_or(std::string_view{});
  ctx.leading_blank =
      !premier && nom_sommet != "li" && !(is_list(nom_sommet) && dans_li);
  return ctx;
}

// REPRISE MI-NŒUD TEXTE : reprend le décodage de `r.noeud_texte` à
// `r.position`. Distingue verbatim (<pre>, tabulation développée, `\n` ->
// saut forcé) de prose (espaces réduits, un seul espace par suite).
bool ReadingModeBuilder::continuer_noeud_texte(const dom::Document& doc, const BlockContext& ctx,
                                               Interrupt& in, Reprise& r) const {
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

    if (ctx.pre) {
      if (cp == U'\n') {
        Glyph g;
        g.hard_break = true;
        g.offset = kNoSource;
        r.glyphes.push_back(g);
        r.col_pre = 0;
      } else if (cp == U'\t') {
        // LA TABULATION VA AU MULTIPLE DE 8 SUIVANT, compté depuis le début
        // de la rangée courante -- une cellule qui la porterait serait
        // invisible ET insélectionnable (char_width('\t') == 0). Les
        // espaces qui la simulent sont DÉCORATIFS (kNoSource) : un octet de
        // tabulation ne correspond à AUCUN d'entre eux en particulier.
        const size_t n_espaces = 8 - (r.col_pre % 8);
        for (size_t k = 0; k < n_espaces; ++k) {
          Glyph g;
          g.ch = U' ';
          g.width = 1;
          g.offset = kNoSource;
          r.glyphes.push_back(g);
        }
        r.col_pre += n_espaces;
      } else {
        const char32_t vu = is_control(cp) ? char32_t(0xFFFD) : cp;
        Glyph g;
        g.ch = vu;
        g.width = char_width(vu);
        g.offset = off;
        g.style = r.style_texte;
        g.node = n;
        r.glyphes.push_back(g);
        r.col_pre += static_cast<size_t>(g.width < 0 ? 0 : g.width);
      }
    } else {
      const bool debut = r.glyphes.empty() || r.glyphes.back().hard_break;
      if (is_space(cp)) {
        if (!r.espace_en_attente && !debut) {
          r.espace_en_attente = true;
          Glyph g;
          g.ch = U' ';
          g.width = 1;
          g.offset = off;
          g.style = r.style_texte;
          g.node = n;
          r.glyphes.push_back(g);
        }
      } else {
        r.espace_en_attente = false;
        const char32_t vu = is_control(cp) ? char32_t(0xFFFD) : cp;
        Glyph g;
        g.ch = vu;
        g.width = char_width(vu);
        g.offset = off;
        g.style = r.style_texte;
        g.node = n;
        r.glyphes.push_back(g);
      }
    }

    // LE DÉCODAGE EST DÉJÀ UNE BOUCLE LONGUE : céder la main ici borne aussi
    // tout ce qui suit -- MÊME GRAIN que la tâche 7 (`continuer_noeud_texte`
    // originale), sur lequel repose la convergence sous rafale continue de
    // `Stop` (web_paint_reading_mode_an_ordinary_paragraph_survives_a_
    // continuous_burst) et la reprise exacte à l'octet en plein milieu d'une
    // séquence UTF-8 (`p` et `espace_en_attente` sont déjà à jour dans `r`).
    in.poll();
    if (in.stopped()) return false;
  }
  r.noeud_texte = dom::kNullNode;
  return true;
}

// RASSEMBLE LE CONTENU EN LIGNE D'UN BLOC, STYLÉ -- PILE EXPLICITE, REPRENABLE.
//
// ⚠️ NE DESCEND JAMAIS DANS UN DESCENDANT DE BLOC : il a son propre Block, et
// le traverser ici peindrait son texte DEUX FOIS. Descend en revanche dans
// TOUT élément EN LIGNE, en accumulant le style (em/strong/code/a[href]) --
// c'est ce qu'un appel récursif ferait porter par la pile d'appel ; ici il
// vit dans chaque entrée de la pile explicite, pour survivre à l'arrêt.
bool ReadingModeBuilder::continuer_rassemblement(const dom::Document& doc,
                                                 const BlockContext& ctx, Interrupt& in,
                                                 Reprise& r) const {
  if (r.noeud_texte.valid()) {
    if (!continuer_noeud_texte(doc, ctx, in, r)) return false;
  }
  while (!r.pile.empty()) {
    if (in.stopped()) return false;
    const Reprise::PileItem it = r.pile.back();
    r.pile.pop_back();
    const dom::NodeId n = it.id;

    const std::optional<dom::NodeKind> k = doc.kind(n);
    if (!k) continue;
    if (*k == dom::NodeKind::Comment || *k == dom::NodeKind::DocumentType) continue;
    if (*k == dom::NodeKind::Text) {
      r.noeud_texte = n;
      r.position = 0;
      r.style_texte = it.style;
      if (!continuer_noeud_texte(doc, ctx, in, r)) return false;
      continue;
    }
    if (*k != dom::NodeKind::Element) continue;
    const std::optional<std::string_view> nom_opt = doc.local_name(n);
    if (!nom_opt) continue;
    const std::string_view nom = *nom_opt;
    if (is_skipped_name(nom)) continue;
    if (nom == "br") {
      // br FORCE une nouvelle rangée -- un marqueur, jamais du contenu peint.
      Glyph g;
      g.hard_break = true;
      g.offset = kNoSource;
      r.glyphes.push_back(g);
      if (ctx.pre) r.col_pre = 0;
      continue;
    }
    if (is_block_name(nom)) continue;  // frontiere de bloc : un AUTRE Block s'en charge

    sshos::Style fils = it.style;
    fils.attrs = static_cast<uint16_t>(fils.attrs | inline_attr(nom));
    // a[href] : SOULIGNÉ EN PERMANENCE (§12 du maître, règle 4 -- `:hover`
    // est impossible et ne le sera jamais).
    if (nom == "a" && doc.attr(n, "href")) fils.attrs |= sshos::attr::Underline;

    std::vector<dom::NodeId> enfants;
    for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
      enfants.push_back(*c);
    }
    for (size_t i = enfants.size(); i > 0; --i) {
      r.pile.push_back(Reprise::PileItem{enfants[i - 1], fils});
    }
  }
  return true;
}

// LE REPLI, REPRENABLE PAR RANGÉE. UNIFIE `<pre>` (BRUTAL, verbatim, jamais
// d'absorption d'espace) et LA PROSE (GREEDY sur frontière de mots, espace de
// coupure absorbé) : les deux partagent la MÊME logique de saut forcé
// (`hard_break`, issu d'un `<br>` ou d'un `\n` de <pre>) -- un saut qui
// termine une rangée déjà accumulée est absorbé SANS rangée vide
// supplémentaire ; un saut rencontré EN TÊTE d'itération (deux sauts
// consécutifs, ou un saut en tout début de bloc) EN PRODUIT une, VIDE.
bool ReadingModeBuilder::continuer_repli(const BlockContext& ctx, uint16_t cols, bool pre,
                                         Interrupt& in, Reprise& r, Block& out) {
  const uint16_t sc = (cols == 0) ? 1 : cols;
  const uint16_t marqueur_l = static_cast<uint16_t>(sshos::text_cells(ctx.marker));
  const uint16_t prefixe_l = static_cast<uint16_t>(sshos::text_cells(ctx.prefix));
  const uint16_t deco_l = static_cast<uint16_t>(ctx.indent + prefixe_l + marqueur_l);
  // PLANCHER À 1 : au bord le plus étroit, le retrait d'une citation dépasse
  // la rangée elle-même -- la décoration se peint quand même en entier (elle
  // n'est jamais tronquée), et le CONTENU garde toujours au moins une colonne
  // pour progresser (question ouverte n° 4, §18 : rien ne se perd).
  const uint16_t large = (sc > deco_l) ? static_cast<uint16_t>(sc - deco_l) : uint16_t(1);

  const std::vector<ReadingModeBuilder::Glyph>& g = r.glyphes;
  size_t& i = r.position_repli;
  while (i < g.size()) {
    if (g[i].hard_break) {
      // Rangée VIDE : un saut en tête d'itération -- soit en tout début de
      // bloc, soit deux sauts consécutifs (une ligne blanche voulue).
      out.rows.push_back(make_row(ctx, out.rows.empty(), cols, g, i, i));
      ++i;
      in.poll();
      if (in.stopped()) return false;
      continue;
    }

    size_t largeur = 0, fin = i, derniere_coupe = 0;
    bool coupe_trouvee = false, deborde = false;
    while (fin < g.size() && !g[fin].hard_break) {
      const size_t w = static_cast<size_t>(g[fin].width < 0 ? 0 : g[fin].width);
      if (largeur + w > large) {
        deborde = true;
        break;
      }
      largeur += w;
      ++fin;
      if (!pre && fin < g.size() && !g[fin].hard_break && g[fin].ch == U' ') {
        derniere_coupe = fin;
        coupe_trouvee = true;
      }
    }
    // REPLI GREEDY SUR FRONTIÈRE DE MOT (prose SEULEMENT) : si la rangée
    // déborde et qu'une coupure a été vue, on recule jusqu'à elle. En <pre>,
    // la coupe reste BRUTALE, à la colonne, quoi qu'il arrive.
    if (!pre && deborde && coupe_trouvee && derniere_coupe > i) fin = derniere_coupe;
    // UN GLYPHE (OU UN MOT) PLUS LARGE QUE LA RANGÉE PASSE QUAND MÊME : le
    // mode lecture ne perd JAMAIS de contenu -- sans cette garde, la boucle
    // n'avancerait pas d'un seul glyphe et tournerait pour toujours.
    if (fin == i) ++fin;

    out.rows.push_back(make_row(ctx, out.rows.empty(), cols, g, i, fin));
    i = fin;
    if (i < g.size() && g[i].hard_break) {
      // Le saut qui termine CETTE rangée est absorbé silencieusement : ce
      // n'est pas une rangée vide EN PLUS, c'est la fin de celle-ci.
      ++i;
    } else if (!pre) {
      // L'ESPACE DE COUPURE DISPARAÎT, verbatim en <pre> : chaque espace y
      // compte, il n'y a rien à absorber.
      while (i < g.size() && !g[i].hard_break && g[i].ch == U' ') ++i;
    }
    in.poll();
    if (in.stopped()) return false;
  }
  return true;
}

// BÂTIT UN SEUL BLOC, EN REPRENANT `en_cours_` LÀ OÙ IL EN ÉTAIT.
Halt ReadingModeBuilder::build_block(const dom::Document& doc, uint16_t cols, bool premier,
                                     bool dernier, bool contenu_avant, Interrupt& in, Block& b) {
  const BlockContext ctx = context_of(doc, b.owner, premier);
  Reprise& r = *en_cours_;

  // <hr> : LA RANGÉE EST LE FILET, PLEINE LARGEUR, ET C'EST TOUT LE BLOC --
  // aucun contenu à rassembler, donc aucune reprise à porter : coût borné par
  // `cols`, jamais par la taille du document.
  if (ctx.fill_rule) {
    b.rows.clear();
    b.rows.push_back(make_rule_row(ctx, /*premiere=*/true, cols));
    if (ctx.leading_blank) b.rows.insert(b.rows.begin(), RowLine{});
    if (dernier && (contenu_avant || !b.rows.empty())) b.rows.push_back(RowLine{});
    return Halt::Done;
  }

  // PHASE 1 : RASSEMBLEMENT, SEMÉ UNE SEULE FOIS (`amorce`) avec le style de
  // base du bloc -- Bold pour un titre, 0 sinon.
  //
  // ⚠️ TOUR DE CORRECTION 1 -- TROIS FORMES, SELON CE QU'EST `b.owner`.
  //
  // (a) UN ÉLÉMENT DE BLOC, CONTENEUR PUR (`<p>`, `<li>`, `<h1>`, un `<div>`
  //     qui ne contient QUE du texte…) : ses ENFANTS sont semés, exactement
  //     comme avant cette tâche.
  //
  // (b) UN ÉLÉMENT DE BLOC, CONTENEUR MIXTE (`<body>` ou `<div>` qui a AU
  //     MOINS UN enfant direct de bloc à côté de texte nu ou d'inline, ex.
  //     `<body>hello<p>world</p>bye</body>`) : RIEN n'est semé -- ce bloc
  //     reste VIDE. Tout son contenu en ligne a été délégué à des
  //     propriétaires de COURSE séparés par block_owners() (cas (c)
  //     ci-dessous) ; le rassembler ICI AUSSI le peindrait deux fois, et
  //     dans le mauvais ordre (« hello »/« bye » avant « world », puisque
  //     ce conteneur est à un indice antérieur à ses propres enfants de
  //     bloc). C'est EXACTEMENT le même traitement qu'un `<div>` qui ne
  //     contient que des `<p>` -- vide, par construction, pas par un cas
  //     particulier de plus.
  //
  // (c) UN PROPRIÉTAIRE DE COURSE (un nœud Texte, ou un Élément EN LIGNE
  //     utilisé comme premier membre d'une course par block_owners()) :
  //     `b.owner` LUI-MÊME est semé, PUIS ses FRÈRES SUIVANTS, jusqu'au
  //     premier frère de bloc (ou la fin) -- jamais ses enfants directement,
  //     ce sont ses FRÈRES qui portent la suite de la course. Les
  //     descendants d'un membre en ligne de la course (un `<div>` niché sous
  //     un `<em>` de la course) restent trouvés par block_owners(), qui
  //     descend dans tout élément non écarté quelle que soit sa nature.
  if (!r.amorce) {
    const std::optional<dom::NodeKind> genre_owner = doc.kind(b.owner);
    const std::optional<std::string_view> nom_owner =
        genre_owner == dom::NodeKind::Element ? doc.local_name(b.owner) : std::nullopt;

    // (d) <script> (TÂCHE 9) : NI (a)/(b)/(c) -- rien à marcher dans l'arbre,
    // son contenu textuel est parti dans PendingScript (TreeBuilder) et
    // l'élément reste vide. `r.glyphes` est semé DIRECTEMENT, ici, avec la
    // déclaration à l'utilisateur (§10.3), plutôt que via `r.pile` :
    // Phase 2 (continuer_repli) ne lit que `r.glyphes`, quelle que soit leur
    // origine, donc le REPLI et la REPRISE restent les MÊMES qu'une course
    // ordinaire -- la rangée se replie au mot à 20 colonnes comme n'importe
    // quel paragraphe (cas
    // web_paint_reading_mode_folds_the_ignored_script_row_instead_of_losing_it).
    if (nom_owner && *nom_owner == "script") {
      static constexpr std::string_view kIgnore =
          "⟨script ignoré : aucun moteur JavaScript avant le jalon 3⟩";
      sshos::Style st;
      st.attrs = sshos::attr::Dim;
      for (size_t p = 0; p < kIgnore.size();) {
        char32_t cp = 0;
        p += utf8_decode(kIgnore, p, cp);
        Glyph g;
        g.ch = cp;
        g.width = char_width(cp);
        // ⚠️ `kNoSource`, ET C'EST LA RÈGLE DE LA TÂCHE 8, PAS UNE EXCEPTION :
        // ce texte N'EST PAS DANS LE DOCUMENT, exactement comme une puce ou
        // un préfixe de citation. Lui donner un décalage réel ferait rendre
        // par text_in_range()/source_at() une déclaration que l'utilisateur
        // n'a jamais tapée, à la place des octets qu'il a sélectionnés.
        g.offset = kNoSource;
        g.style = st;
        // ⚠️ LE NŒUD, LUI, EST BIEN CELUI DU <script> : le hit-test répond
        // l'élément réel, et la rangée se comporte comme n'importe quelle
        // autre -- SEUL `offset` est décoratif, pas `node`.
        g.node = b.owner;
        r.glyphes.push_back(g);
      }
      // RIEN À MARCHER DANS L'ARBRE (l'élément est vide) : Phase 1 « DOM »
      // n'a rien à faire ici, et se déclare terminée directement.
      r.rassemblement_fini = true;
    } else {
      sshos::Style base;
      base.attrs = ctx.attrs;
      const bool owner_est_bloc =
          genre_owner == dom::NodeKind::Element && nom_owner && is_block_name(*nom_owner);
      std::vector<dom::NodeId> membres;
      if (owner_est_bloc) {
        if (!contient_un_bloc(b.owner)) {   // (a) pur : ses enfants
          for (std::optional<dom::NodeId> c = doc.first_child(b.owner); c;
               c = doc.next_sibling(*c)) {
            membres.push_back(*c);
          }
        }
        // (b) mixte : `membres` reste vide, délibérément.
      } else {
        // (c) course : lui-même, puis ses frères jusqu'à la première
        // frontière -- un BLOC, ou un HABILLAGE EN LIGNE QUI EN CONTIENT UN.
        // Les deux ont leur(s) propre(s) entrée(s) dans block_owners() ; les
        // rassembler ici les peindrait une seconde fois, hors de leur ordre.
        // MÊME DÉCISION, MÊMES TROIS SORTES qu'à block_owners() : c'est un
        // seul prédicat lu à deux endroits, plus deux tables qui divergent.
        membres.push_back(b.owner);
        for (std::optional<dom::NodeId> c = doc.next_sibling(b.owner); c;
             c = doc.next_sibling(*c)) {
          const std::optional<dom::NodeKind> k = doc.kind(*c);
          if (!k || *k == dom::NodeKind::Comment || *k == dom::NodeKind::DocumentType) continue;
          if (*k == dom::NodeKind::Element) {
            const std::optional<std::string_view> nom = doc.local_name(*c);
            if (nom && is_skipped_name(*nom)) continue;
            if (nom && is_block_name(*nom)) break;       // frontière : la course finit ici
            if (contient_un_bloc(*c)) break;             // habillage transparent : idem
          }
          membres.push_back(*c);
        }
      }
      for (size_t i = membres.size(); i > 0; --i) {
        r.pile.push_back(Reprise::PileItem{membres[i - 1], base});
      }
    }
    r.amorce = true;
  }

  if (!r.rassemblement_fini) {
    if (!continuer_rassemblement(doc, ctx, in, r)) return Halt::Stopped;
    r.rassemblement_fini = true;
    // ESPACES DE BORD, UNE SEULE FOIS -- jamais en <pre> (verbatim).
    if (!ctx.pre) {
      while (!r.glyphes.empty() && !r.glyphes.front().hard_break &&
             r.glyphes.front().ch == U' ') {
        r.glyphes.erase(r.glyphes.begin());
      }
      while (!r.glyphes.empty() && !r.glyphes.back().hard_break && r.glyphes.back().ch == U' ') {
        r.glyphes.pop_back();
      }
    }
  }

  // PHASE 2 : REPLI. Un changement de largeur entre deux tentatives ne rejette
  // que cette phase -- le rassemblement, lui, ne dépend pas de `cols`.
  if (r.cols != cols) {
    r.position_repli = 0;
    b.rows.clear();
    r.cols = cols;
  }

  if (r.glyphes.empty()) {
    // NI CONTENU NI SÉPARATEUR (un bloc réduit à des blancs) -- sauf la
    // rangée vide de l'interligne, posée plus bas si la quatrième clause
    // (propriétaire de liste) le demande.
    //
    // ⚠️ TÂCHE 12 -- SAUF UN MARQUEUR, ET CE N'EST PAS DU STYLE. Un `<li>`
    // dont TOUT le contenu est parti dans des blocs enfants
    // (`<li><ul>…</ul></li>`) ou qui est réduit à du blanc n'a aucun glyphe à
    // lui, et sa puce disparaissait donc SILENCIEUSEMENT : le critère de fin
    // écrit du jalon est « un .html local se lit : titres, paragraphes,
    // LISTES ». La rangée porte les décorations et RIEN d'autre -- toutes
    // (Style{}, kNullNode, kNoSource), donc invisible à text_in_range() et à
    // source_at(), exactement comme n'importe quelle puce.
    // ⚠️ `b.rows.empty()` : cette branche est REJOUÉE à chaque reprise d'un
    // bloc interrompu, et sans elle la puce s'empilerait une fois par
    // tentative. `ctx.marker` n'est non vide que sur un `<li>` (ou sur le
    // premier enfant filtré auquel il délègue, voir context_of()).
    if (!ctx.marker.empty() && b.rows.empty()) {
      b.rows.push_back(make_row(ctx, /*premiere=*/true, cols, std::vector<Glyph>{}, 0, 0));
    }
  } else if (!continuer_repli(ctx, cols, ctx.pre, in, r, b)) {
    return Halt::Stopped;
  }

  if (ctx.rule_under && !b.rows.empty()) {
    b.rows.push_back(make_rule_row(ctx, /*premiere=*/false, cols));
  }

  // LA QUATRIÈME CLAUSE DE L'INTERLIGNE : un <div> qui ne contient que des
  // <p> ne doit PAS ouvrir de ligne blanche, mais un <ul> qui a AU MOINS UN
  // <li>, et qui n'a jamais de contenu à lui, DOIT porter celle qui sépare
  // la liste de ce qui précède.
  // ⚠️ TOUR DE CORRECTION 1 (minor) : `ctx.list_has_items`, PAS
  // `ctx.is_list_container` seul -- une liste SANS AUCUN <li> n'a RIEN à
  // séparer de ce qui précède, et réclamer la clause quand même ouvrait
  // DEUX rangées vides consécutives (celle-ci, PUIS celle du bloc suivant,
  // qui la croit être du contenu réel et ouvre la sienne à son tour).
  if (ctx.leading_blank && (!b.rows.empty() || (ctx.is_list_container && ctx.list_has_items))) {
    b.rows.insert(b.rows.begin(), RowLine{});
  }

  // LA RANGÉE DE FIN DE DOCUMENT (justifiée empiriquement, voir
  // Block::built_at_last) : le DERNIER propriétaire de block_owners() porte
  // une rangée vide de queue, dès lors que LUI ou un bloc antérieur a produit
  // du contenu -- jamais sur un document entièrement vide.
  // Cas : web_paint_reading_mode_head_and_comments_paint_nothing (hauteur 2
  // pour un unique bloc visible), web_paint_reading_mode_puts_a_blank_row_
  // between_two_blocks (hauteur 4, PAS 3 : ni le seul interligne EN TÊTE des
  // quatre clauses, ni une rangée de fin systématique par bloc, ne
  // l'expliquent seuls).
  if (dernier && (contenu_avant || !b.rows.empty())) {
    b.rows.push_back(RowLine{});
  }
  return Halt::Done;
}

Halt ReadingModeBuilder::rebuild(const dom::Document& doc, uint16_t cols, Interrupt& in,
                                 DisplayList& out) {
  // ⚠️ IL N'Y A PAS DE out.clear(). Voir le commentaire de rebuild() dans
  // reading_mode.hpp -- ÉCRAN BLANC AU PREMIER REDIMENSIONNEMENT sinon.
  // LES DEUX TABLES DE COÛT, D'ABORD -- block_owners(), context_of() et
  // build_block() les lisent toutes les trois.
  calculer_contient_bloc(doc);
  rang_ol_ = dom::kNullNode;
  rangs_.clear();
  const std::vector<dom::NodeId> proprietaires = block_owners(doc);
  out.resize_owners(proprietaires);

  // ⚠️ « PREMIER » N'EST PAS L'INDICE 0, DEPUIS CETTE TÂCHE. block_owners()
  // place désormais TOUJOURS <body> en tête (index 0), pour porter le texte
  // nu d'un document sans balise -- mais <body> lui-même ne produit AUCUNE
  // rangée dans le cas ordinaire (tous ses enfants directs sont des éléments
  // de bloc). Si « premier » restait `i == 0`, le PREMIER bloc VISIBLE du
  // document (un `<h1>` en tête, par exemple) se verrait à l'indice 1, donc
  // PAS premier, et gagnerait une rangée vide au-dessus de lui -- faux : « un
  // titre en tête de document commence à la rangée 0 » (§10.3, tâche 8).
  // `contenu_deja_vu` piste, EN UNE PASSE, si un bloc d'indice STRICTEMENT
  // inférieur a déjà produit une rangée -- que ce bloc vienne d'être rebâti
  // ou qu'il ait été sauté (déjà à jour, son compte de rangées reste exact).
  // Cas : web_paint_reading_mode_head_and_comments_paint_nothing,
  // web_paint_reading_mode_wraps_a_paragraph_at_the_viewport_width.
  // ⚠️ « DERNIER » -- SYMÉTRIQUE DE « PREMIER », voir Block::built_at_last.
  // `contenu_deja_vu`, au moment où l'on atteint le DERNIER propriétaire,
  // c'est `contenu_avant` : « un bloc STRICTEMENT antérieur a-t-il déjà
  // produit une rangée ». Le dernier bloc lui-même peut encore en ajouter une
  // (son propre contenu, ou son propre interligne) après ce point -- c'est
  // pourquoi la décision de la rangée de fin, dans build_block(), regarde
  // `contenu_avant || !b.rows.empty()` et non `contenu_avant` seul.
  bool contenu_deja_vu = false;
  for (size_t i = 0; i < proprietaires.size(); ++i) {
    Block& b = out.block_at(i);
    const bool premier = !contenu_deja_vu;
    const bool dernier = (i + 1 == proprietaires.size());
    const bool perime = b.owner != proprietaires[i] ||
                        doc.subtree_modified(proprietaires[i]) > b.built_at_revision ||
                        b.built_at_cols != cols || b.built_at_first != premier ||
                        b.built_at_last != dernier;
    if (!perime) {
      if (!b.rows.empty()) contenu_deja_vu = true;
      continue;
    }

    in.poll();
    if (in.stopped()) {
      out.reindex();
      return Halt::Stopped;
    }

    // REPRISE INTRA-BLOC : si `en_cours_` porte déjà CE propriétaire, on
    // continue son état tel quel (`b.rows` compris). Sinon, on repart de
    // zéro.
    if (!en_cours_ || en_cours_->owner != proprietaires[i]) {
      en_cours_.emplace();
      en_cours_->owner = proprietaires[i];
      b.owner = proprietaires[i];
      b.rows.clear();
    }

    if (build_block(doc, cols, premier, dernier, contenu_deja_vu, in, b) == Halt::Stopped) {
      out.reindex();
      return Halt::Stopped;
    }
    en_cours_.reset();
    b.built_at_revision = doc.revision();
    b.built_at_cols = cols;
    b.built_at_first = premier;
    b.built_at_last = dernier;
    out.note_rebuilt();
    if (!b.rows.empty()) contenu_deja_vu = true;
  }
  out.reindex();
  return Halt::Done;
}

}  // namespace sshos::web::paint
