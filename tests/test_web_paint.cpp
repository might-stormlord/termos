#include "web/paint/reading_mode.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/html_page.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/parser.hpp"
#include "web/paint/display_list.hpp"
#include "web/url/url.hpp"

using namespace sshos::web;
using namespace sshos::web::dom;
using namespace sshos::web::paint;

namespace {

// Un document HTML complet -> un Document analysé. Passe par le VRAI
// analyseur, jamais par un arbre monté à la main : un arbre fabriqué par le
// test ne prouverait rien sur les étendues source, qui sont exactement ce que
// col_source et text_in_range() exploitent.
// ⚠️ IL NE PEUT PAS S'APPELER `Page` : `using namespace sshos::web;` rend
// `sshos::web::Page` visible au même endroit, et les deux noms seraient
// AMBIGUS -- une erreur de compilation qu'on met dix minutes à lire.
struct Analysee {
  dom::Document doc;
  dom::Mutation mut{doc};
  html::HtmlParser parser{mut, doc.root()};
  explicit Analysee(const std::string& html) {
    parser.append(html);
    parser.close();
    Interrupt libre;
    // ⚠️ UN SIXIÈME HELPER QUE LA TÂCHE 9 DOIT REPRENDRE, NON NOMMÉ PAR SON
    // BRIEF (qui ne nommait que `Lu::Lu()` pour ce fichier) : cette boucle
    // `while (... != Done) {}` au corps VIDE tournait pour toujours dès
    // qu'une fixture portait un `<script>` -- mesuré,
    // web_paint_reading_mode_paints_nothing_for_a_style_or_script_inside_the_body
    // (tâche 2) en porte un et a gelé sans cette branche.
    for (;;) {
      const html::ParseStatus s = parser.pump(libre);
      if (s == html::ParseStatus::AwaitingScript) { parser.resume_after_script(); continue; }
      if (s == html::ParseStatus::Done) break;
    }
  }
};

// Le texte d'une rangée de la liste, segments concaténés, DÉCORATIONS
// COMPRISES, sans les espaces de fin -- même convention que le brief de la
// tâche 8 : aucune rangée produite par le repli ne se termine légitimement
// par une espace peinte, donc ce trim n'affaiblit aucune assertion
// existante, et il évite qu'un cas neuf doive compter des espaces de coupure
// laissées en bout de rangée.
std::string row_text(const DisplayList& l, uint32_t y) {
  std::string out;
  if (y >= l.height()) return out;
  for (const Segment& s : l.row(y).segments) out += s.text;
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

// Les attributs de la colonne x de la rangée y. `col_source` a UNE entrée par
// colonne peinte : c'est lui qui donne la largeur d'un segment, jamais
// text.size() -- un idéogramme fait deux colonnes pour trois octets.
uint16_t attrs_at(const DisplayList& l, uint32_t y, uint16_t x) {
  if (y >= l.height()) return 0;
  uint16_t debut = 0;
  for (const Segment& s : l.row(y).segments) {
    const uint16_t large = static_cast<uint16_t>(s.col_source.size());
    if (x < debut + large) return s.style.attrs;
    debut = static_cast<uint16_t>(debut + large);
  }
  return 0;
}

// Analyse `src`, bâtit la liste d'affichage à `cols`, et GARDE les deux
// vivants : `Document` n'est ni copiable ni déplaçable (document.hpp), donc
// ce helper ne peut pas RENDRE un document -- il le CONTIENT.
class Lu {
 public:
  Lu(std::string_view src, uint16_t cols) {
    dom::Mutation mut(doc_);
    html::HtmlParser p(mut, doc_.root());
    p.append(src);
    p.close();
    Interrupt none;
    // Alimenté en entier puis clos, Interrupt libre : les seules issues sont
    // Done et, depuis la tâche 9, AwaitingScript -- résolu par
    // resume_after_script(), SANS exécuter le script (décision 5, aucun
    // moteur JavaScript avant le J3).
    for (;;) {
      const html::ParseStatus s = p.pump(none);
      if (s == html::ParseStatus::AwaitingScript) { p.resume_after_script(); continue; }
      CHECK(s == html::ParseStatus::Done);
      break;
    }
    Interrupt none2;
    CHECK(builder_.rebuild(doc_, cols, none2, list_) == Halt::Done);
  }
  [[nodiscard]] const paint::DisplayList& list() const { return list_; }
  [[nodiscard]] const dom::Document& doc() const { return doc_; }
  [[nodiscard]] size_t rank_steps() const { return builder_.rank_steps_for_tests(); }

 private:
  dom::Document doc_;
  paint::ReadingModeBuilder builder_;
  paint::DisplayList list_;
};

}  // namespace

TEST(web_paint_reading_mode_wraps_a_paragraph_at_the_viewport_width) {
  Analysee p("<p>the quick brown fox jumps over the lazy dog</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 10, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("the quick"));
  CHECK_EQ(row_text(l, 1), std::string("brown fox"));
  CHECK_EQ(row_text(l, 2), std::string("jumps over"));
  CHECK_EQ(row_text(l, 3), std::string("the lazy"));
  CHECK_EQ(row_text(l, 4), std::string("dog"));
  // 2, PAS 1, DEPUIS LA TÂCHE 8 : block_owners() place TOUJOURS <body> en
  // tête (pour porter un document sans balise), et il compte comme un bloc
  // rebâti même quand son propre contenu direct est vide.
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(2));

  // UNE LARGEUR AUTRE DONNE UNE MISE EN PAGE AUTRE, et c'est le seul oracle
  // qui vaille pour un repli : comparer à une constante ne prouve pas que la
  // largeur est LUE.
  DisplayList large;
  CHECK(b.rebuild(p.doc, 60, in, large) == Halt::Done);
  CHECK_EQ(row_text(large, 0), std::string("the quick brown fox jumps over the lazy dog"));
}

TEST(web_paint_reading_mode_puts_a_blank_row_between_two_blocks) {
  Analysee p("<p>un</p><p>deux</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("un"));
  CHECK_EQ(row_text(l, 1), std::string(""));
  CHECK_EQ(row_text(l, 2), std::string("deux"));
  CHECK_EQ(l.height(), uint32_t(4));   // la rangée vide du second bloc compte
  // 3, PAS 2, DEPUIS LA TÂCHE 8 : <body> compte comme un bloc rebâti en plus
  // des deux <p>.
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(3));
}

TEST(web_paint_reading_mode_collapses_runs_of_whitespace) {
  // RÈGLE CSS `white-space: normal`, APPLIQUÉE PAR ÉLÉMENT FAUTE DE CASCADE :
  // suites d'espaces, tabulations et retours à la ligne -> un espace unique.
  // Le <pre> qui y échappe est la tâche 8.
  Analysee p("<p>  a\n\n   b\t\tc  </p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("a b c"));
}

TEST(web_paint_reading_mode_ignores_the_head_and_paints_only_the_body) {
  // « style, title, head et ses enfants : RIEN » (§10.3). Sans cette règle, le
  // titre de la page s'imprimerait en tête du document -- ce qu'aucun
  // navigateur ne fait, et ce qu'un lecteur prendrait pour un paragraphe.
  Analysee p("<html><head><title>Titre</title></head><body><p>corps</p></body></html>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("corps"));
  CHECK_EQ(l.height(), uint32_t(2));
}

TEST(web_paint_reading_mode_paints_nothing_for_a_style_inside_the_body) {
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2, ET IL FERME UN TROU MESURÉ. Le corps
  // annonçait que `..._ignores_the_head_and_paints_only_the_body` discriminait
  // la liste `style`/`title`/`script` de gather(). Il ne le fait PAS :
  // rebuild() ne parcourt que les enfants de <body>, donc le <head> et son
  // <title> ne sont JAMAIS visités -- ce cas-là tient par la RACINE du
  // parcours, pas par la liste de noms. La liste ne sert que lorsque l'un des
  // trois est DANS le corps, ce qui est le cas ordinaire d'une vraie page :
  // sans elle, la feuille de style s'imprime comme un paragraphe.
  //
  // ⚠️ RENOMMÉ ET `<script>` RETIRÉ DE LA FIXTURE PAR LA TÂCHE 9 : le nom
  // d'origine disait « style OU script », et c'était vrai jusqu'à cette
  // tâche -- <script> est désormais un propriétaire de bloc ORDINAIRE (il
  // gagne sa rangée « ⟨script ignoré⟩ », voir
  // web_paint_reading_mode_says_a_script_was_ignored_instead_of_hiding_it),
  // donc l'assertion « il ne peint rien » serait devenue FAUSSE si le nom et
  // la fixture n'avaient pas bougé avec le comportement. `<style>` et
  // `<title>` restent dans `is_skipped_name()`, inchangés.
  Analysee p("<body><p>avant</p><style>x{}</style>"
             "<title>T</title><p>apres</p></body>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("avant"));
  CHECK_EQ(row_text(l, 2), std::string("apres"));
  CHECK_EQ(l.height(), uint32_t(4));
  // 3, PAS 2, DEPUIS LA TÂCHE 8 : <body> compte comme un bloc rebâti en plus
  // des deux <p> (style/title dans le corps ne produisent pas de bloc).
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(3));
}

TEST(web_paint_reading_mode_never_emits_an_empty_block_for_stray_whitespace) {
  // LE RETOUR À LA LIGNE ENTRE DEUX BALISES EST UN NŒUD TEXTE, et il est
  // DIRECTEMENT sous <body>. Sans la coupe des blocs vides, un fichier .html
  // formaté à la main -- c'est-à-dire tous -- gagnerait une rangée vide entre
  // CHAQUE paire de balises.
  Analysee p("<body>\n  <p>un</p>\n  <p>deux</p>\n</body>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("un"));
  CHECK_EQ(row_text(l, 2), std::string("deux"));
  CHECK_EQ(l.height(), uint32_t(4));
}

// ⚠️ RENOMMÉ DEPUIS LA TÂCHE 8 : le brief de la tâche 8 réécrit un cas NOMMÉ
// À L'IDENTIQUE (`web_paint_text_in_range_skips_the_tags`, plus bas dans ce
// fichier, avec &amp; et les décalages d'octets exacts) sans savoir que la
// tâche 7 en avait déjà un sous ce nom -- une redéfinition, pas une
// variante. Les deux couvrent des bords distincts (ici : les BORNES exactes
// et la plage [0, taille) ; plus bas : la résolution d'une référence de
// caractère), donc aucun des deux n'est retiré -- celui-ci est renommé.
TEST(web_paint_text_in_range_skips_the_tags_and_the_bounds_are_exact) {
  // ⚠️ CE N'EST PAS source.substr(a, b - a). Sur `<b>gras</b>` la liste rend
  // « gras », JAMAIS la balise -- c'est toute la raison pour laquelle la
  // sélection lira la LISTE et non la source ni la grille. Sur un îlot pixel
  // la grille rendrait un mur de ▀, et sur un « é » décomposé un « e » nu.
  const std::string html = "<p>a<b>gras</b>b</p>";
  Analysee p(html);
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("agrasb"));

  // La plage [0, taille) rend TOUT le texte peint, et rien d'autre.
  CHECK_EQ(l.text_in_range(0, html.size()), std::string("agrasb"));
  // « gras » commence à l'octet 6 de la source (`<p>a<b>` = 7 octets, donc
  // 'g' est à 7) et finit à 11. La balise n'y est pas.
  CHECK_EQ(l.text_in_range(7, 11), std::string("gras"));
  CHECK_EQ(l.text_in_range(11, 7), std::string("gras"));   // bornes échangées : idem
  CHECK_EQ(l.text_in_range(3, 4), std::string("a"));
  CHECK_EQ(l.text_in_range(4, 7), std::string(""));        // que du balisage
  CHECK_EQ(l.text_in_range(0, 0), std::string(""));
}

TEST(web_paint_source_at_is_the_exact_reciprocal_of_the_painted_columns) {
  Analysee p("<p>abc def</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  // « abc def » commence à l'octet 3.
  CHECK(l.source_at(0, 0) == std::optional<size_t>(3));
  CHECK(l.source_at(2, 0) == std::optional<size_t>(5));
  CHECK(l.source_at(4, 0) == std::optional<size_t>(7));
  // UNE ENTRÉE PAR COLONNE RÉELLEMENT PEINTE, NI PLUS NI MOINS : au-delà du
  // texte il n'y a AUCUNE cellule sélectionnable, sinon on pourrait
  // sélectionner de l'invisible.
  CHECK(!l.source_at(7, 0).has_value());
  CHECK(!l.source_at(0, 99).has_value());

  // ET LE NŒUD, pour le clic de la tâche 11 : c'est le nœud TEXTE, PAS le
  // <p> qui le porte, depuis la tâche 8 -- link_at() remontera parent()
  // jusqu'à l'ancre (§12), ce qui rend cliquable un <strong> DANS un <a>.
  CHECK(l.node_at(0, 0) == *p.doc.first_child(*p.doc.first_child(p.doc.body())));
  CHECK(l.node_at(7, 0) == sshos::web::dom::kNullNode);
  CHECK(l.node_at(0, 99) == sshos::web::dom::kNullNode);
}

TEST(web_paint_a_wide_glyph_owns_two_columns_with_the_same_offset) {
  // « 日 » fait DEUX colonnes et TROIS octets. Une entrée de col_source par
  // colonne peinte, les deux portant le même décalage : sans cela,
  // source_at(1, 0) désignerait le caractère SUIVANT, et la sélection du J4
  // copierait un caractère de trop à chaque idéogramme.
  Analysee p("<p>日x</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK(l.source_at(0, 0) == std::optional<size_t>(3));
  CHECK(l.source_at(1, 0) == std::optional<size_t>(3));
  CHECK(l.source_at(2, 0) == std::optional<size_t>(6));
  CHECK(!l.source_at(3, 0).has_value());

  // ⚠️ ET text_in_range() SUR LE MÊME SEGMENT, AJOUT AU CORPS DE LA TÂCHE 2 :
  // le corps annonçait que remplacer `col += char_width(cp)` par `++col`
  // ferait tomber CE cas. Il ne le faisait pas -- `col` n'existe que dans
  // text_in_range(), et le cas n'appelait que source_at(). Avec `++col`, le
  // 'x' relit col_source[1], qui vaut 3 (la seconde colonne du 日), et la
  // plage [3,6) rend « 日x » au lieu de « 日 ».
  CHECK_EQ(l.text_in_range(3, 6), std::string("日"));
  CHECK_EQ(l.text_in_range(6, 7), std::string("x"));
}

TEST(web_paint_reading_mode_never_loses_a_glyph_wider_than_the_row) {
  // UN GLYPHE PLUS LARGE QUE LA RANGÉE PASSE QUAND MÊME : le mode lecture ne
  // perd JAMAIS de contenu. Sans `if (fin == i) ++fin;` la boucle de repli
  // n'avance pas d'un seul glyphe et le moteur TOURNE POUR TOUJOURS -- c'est
  // le superviseur de délai du harnais qui le dirait, et c'est le bon rouge.
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2 : aucune fixture n'avait de glyphe
  // plus large que sa rangée, donc la seule garde de PROGRÈS de la boucle
  // n'était exercée nulle part.
  Analysee p("<p>日x</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 1, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("日"));
  CHECK_EQ(row_text(l, 1), std::string("x"));

  // ET UNE LARGEUR NULLE NE BOUCLE PAS DAVANTAGE. ⚠️ CETTE SECONDE MOITIÉ NE
  // DISCRIMINE PAS `sc = (cols == 0) ? 1 : cols` : mesuré, ce garde est un
  // MUTANT ÉQUIVALENT au J2, parce que c'est `if (fin == i) ++fin;` qui
  // garantit le progrès, à sc = 0 comme à sc = 1. Elle est ici pour que la
  // largeur nulle reste un cas TRAVERSÉ, pas pour prétendre le couvrir.
  DisplayList zero;
  CHECK(b.rebuild(p.doc, 0, in, zero) == Halt::Done);
  CHECK_EQ(zero.height(), l.height());
}

TEST(web_paint_reading_mode_stops_inside_the_wrapping_loop_too) {
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2, ET IL FERME UN TROU MESURÉ. Dans
  // `..._stops_when_interrupted`, la source rend vrai dès la 256ᵉ opération,
  // c'est-à-dire PENDANT gather() -- donc c'est le `if (in.stopped())` qui
  // SUIT gather() qui rend Halt::Stopped, et celui de la boucle de repli
  // n'est jamais atteint. Ici le bloc fait 150 glyphes (gather en consomme
  // 150 des 256) et le repli à une colonne en produit 150 de plus : la 256ᵉ
  // opération tombe DANS le repli. Sans sa garde, le bloc va jusqu'au bout,
  // gagne sa rangée vide, et la liste rend 151 rangées au lieu de s'arrêter.
  std::string html = "<p>";
  html += std::string(150, 'a');
  html += "</p><p>second</p>";
  Analysee p(html);
  DisplayList partiel;
  ReadingModeBuilder b;
  Interrupt arrete([] { return true; });
  CHECK(b.rebuild(p.doc, 1, arrete, partiel) == Halt::Stopped);
  // IL A COMMENCÉ LE BLOC -- donc l'arrêt est bien tombé dans le repli...
  CHECK(partiel.height() > 0);
  // ...ET IL NE L'A PAS FINI : 150 rangées de texte plus la rangée vide.
  CHECK(partiel.height() < 151);
}

TEST(web_paint_reading_mode_stops_when_interrupted) {
  // ⚠️ LE DOCUMENT DOIT DÉPASSER 256 GLYPHES : Interrupt::poll() ne consulte
  // sa source qu'un passage sur kPollInterval. Sous ce seuil, le cas passerait
  // au vert sans avoir rien exercé.
  std::string html = "<p>";
  for (int i = 0; i < 200; ++i) html += "mot ";
  html += "</p><p>second</p>";
  Analysee p(html);
  DisplayList complet;
  ReadingModeBuilder b;
  Interrupt libre;
  CHECK(b.rebuild(p.doc, 20, libre, complet) == Halt::Done);

  DisplayList partiel;
  Interrupt arrete([] { return true; });
  CHECK(b.rebuild(p.doc, 20, arrete, partiel) == Halt::Stopped);
  CHECK(partiel.height() < complet.height());

  // ET LA PASSE SUIVANTE, ARRÊT LEVÉ, DONNE EXACTEMENT LA MÊME CHOSE QU'UNE
  // PASSE JAMAIS INTERROMPUE : c'est ce que le moteur fait (needs_layout reste
  // vrai, interrupt_->reset() avant l'appel, renderer.cpp:435).
  DisplayList repris;
  Interrupt relance;
  CHECK(b.rebuild(p.doc, 20, relance, repris) == Halt::Done);
  CHECK_EQ(repris.height(), complet.height());
  CHECK_EQ(row_text(repris, 0), row_text(complet, 0));
}

TEST(web_paint_a_deeply_nested_document_does_not_blow_the_stack) {
  // ⚠️ CONSTAT C2 DE LA REVUE (tâche 2). `gather()` était RÉCURSIVE, d'un
  // niveau de pile par niveau d'imbrication, sans aucune borne. Rien en amont
  // ne borne la profondeur : `Loader::kMaxFileBytes` vaut 8 Mio et
  // `Document::kMaxNodes` vaut 2²⁰. MESURÉ, `ulimit -s` = 8192 : 45 000
  // niveaux -- 135 018 octets, soit 1,6 % du plafond que le chargeur accepte
  // -- tuaient le processus par SIGSEGV. Ce cas ne rougit donc pas sur une
  // assertion : le processus ouvrier DISPARAÎT, et le harnais le rapporte
  // comme « processus ouvrier interrompu ».
  //
  // 60 000 NIVEAUX, ET PAS 45 000 : la profondeur de rupture dépend de la
  // taille de trame, donc du compilateur et du niveau d'optimisation. Le cas
  // doit rester au rouge sous les DEUX configurations, pas seulement en
  // Release.
  //
  // ⚠️ LE CORRECTIF NE TRONQUE RIEN, et c'est la moitié de l'assertion : le
  // texte du fond de l'arbre est bel et bien peint. Un `kMaxDepth` l'aurait
  // perdu, alors que « le mode lecture ne perd jamais de contenu » est un
  // invariant que ce fichier tient partout ailleurs.
  //
  // ⚠️ AJOUT DE LA TÂCHE 7 : L'ARBRE N'EST PLUS BÂTI PAR LE VRAI ANALYSEUR,
  // ET C'EST DÉLIBÉRÉ, PAS UNE PERTE DE COUVERTURE. `Mutation::touch()` (§9)
  // marche la chaîne d'ancêtres à CHAQUE insertion -- un analyseur qui ouvre
  // 60 000 balises l'une après l'autre, chacune sous la précédente DÉJÀ
  // ATTACHÉE au document, paierait O(profondeur) par balise, soit O(n²) au
  // total : MESURÉ, plus de 30 s pour ce nombre exact de niveaux, largement
  // au-delà du délai du harnais -- et ce serait vrai même avec `gather()`
  // parfaitement correcte, ce qui rendrait ce cas rouge pour la MAUVAISE
  // raison. Ce que ce cas vérifie -- gather() ne fait pas sauter la pile sur
  // un DOCUMENT profond -- ne dépend en rien de COMMENT ce document a été
  // construit. La construction ci-dessous bâtit la chaîne DE BAS EN HAUT,
  // détachée : chaque nouveau parent est fraîchement créé, donc SANS PARENT
  // au moment de son insertion, et touch() s'y arrête au premier pas -- O(1)
  // par étape, O(n) au total (MESURÉ : 67,7 ms pour 80 000 niveaux, contre
  // plus de 30 000 ms en attachant un niveau à la fois à un arbre déjà
  // enraciné). Un SEUL insert_before() final raccroche la chaîne complète à
  // <body> ; son coût est celui de la profondeur de <body> (quelques pas),
  // jamais celui de la chaîne. La FORME finale de l'arbre -- une chaîne de
  // 60 000 <b> sous <body>, une feuille texte « coucou » au fond -- est
  // EXACTEMENT celle qu'un document.write aurait produite de haut en bas ;
  // gather() ne sait pas comment un arbre a été construit, seulement ce qu'il
  // contient. La couverture du VRAI analyseur sur un HTML profondément
  // imbriqué, elle, reste ailleurs dans ce jalon (les cas du tokeniseur et de
  // TreeBuilder), qui n'exercent jamais des dizaines de milliers de niveaux.
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId html = mut.create_element("html", dom::SourceSpan{});
  CHECK(mut.insert_before(doc.root(), html, dom::kNullNode));
  const dom::NodeId body = mut.create_element("body", dom::SourceSpan{});
  CHECK(mut.insert_before(html, body, dom::kNullNode));

  dom::NodeId sommet = mut.create_text("coucou", dom::SourceSpan{});
  for (int i = 0; i < 60000; ++i) {
    const dom::NodeId parent = mut.create_element("b", dom::SourceSpan{});
    CHECK(mut.insert_before(parent, sommet, dom::kNullNode));
    sommet = parent;
  }
  CHECK(mut.insert_before(body, sommet, dom::kNullNode));

  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("coucou"));
}

TEST(web_paint_a_comment_in_the_body_paints_nothing) {
  // ⚠️ CE CAS DONNE À `Mutation::create_comment()` SON UNIQUE APPELANT (constat
  // I4 de la revue : elle n'en avait AUCUN, ni production ni test). Le
  // tokeniseur du J2 avale `<!--…-->` dans BogusComment, donc le nœud Comment
  // est posé ICI par la porte unique -- exactement ce que
  // `TreeBuilder::on(const CommentToken&)` fera à la tâche 6. Le cas fige deux
  // comportements RÉELS que rien n'exerçait : `append_data()` accepte un nœud
  // Comment, et le mode lecture NE LE PEINT PAS.
  Analysee p("<body><p>avant</p><p>apres</p></body>");
  const sshos::web::dom::NodeId c =
      p.mut.create_comment("cache", sshos::web::dom::SourceSpan{5, 10});
  CHECK(c.valid());
  CHECK(p.mut.append_data(c, " encore", sshos::web::dom::SourceSpan{10, 17}));
  CHECK_EQ(std::string(*p.doc.data(c)), std::string("cache encore"));
  CHECK(p.mut.insert_before(p.doc.body(), c, kNullNode));

  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("avant"));
  CHECK_EQ(row_text(l, 2), std::string("apres"));
  // LE COMMENTAIRE N'A PRODUIT AUCUN BLOC : deux <p>, quatre rangées -- plus
  // <body> lui-même (tâche 8), qui compte comme un bloc rebâti en plus.
  CHECK_EQ(l.height(), uint32_t(4));
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(3));
}

// ----------------------------------------------------------------------------
// LA MARQUE MONOTONE (tâche 7) : les trois entrées de péremption, la reprise,
// le différentiel de bout en bout.
// ----------------------------------------------------------------------------

namespace {

// Un arbre minimal SANS analyseur : trois paragraphes sous <body>, chacun avec
// son texte. Bâti par la porte, comme tout le reste.
struct TroisParagraphes {
  dom::Document doc;
  dom::NodeId body, p1, p2, p3;
  explicit TroisParagraphes() {
    dom::Mutation mut(doc);
    const dom::NodeId html = mut.create_element("html", {0, 0});
    (void)mut.insert_before(doc.root(), html, dom::kNullNode);
    const dom::NodeId head = mut.create_element("head", {0, 0});
    (void)mut.insert_before(html, head, dom::kNullNode);
    body = mut.create_element("body", {0, 0});
    (void)mut.insert_before(html, body, dom::kNullNode);
    p1 = ajoute(mut, "un deux trois quatre cinq", 0);
    p2 = ajoute(mut, "six sept huit neuf dix", 40);
    p3 = ajoute(mut, "onze douze treize quatorze", 80);
  }
  dom::NodeId ajoute(dom::Mutation& mut, std::string_view texte, size_t at) {
    const dom::NodeId p = mut.create_element("p", {at, at + 3});
    (void)mut.insert_before(body, p, dom::kNullNode);
    const dom::NodeId t = mut.create_text(texte, {at + 3, at + 3 + texte.size()});
    (void)mut.insert_before(p, t, dom::kNullNode);
    return p;
  }
};

// Une Interrupt qui s'arme à la n-ième CONSULTATION de sa source -- pas au
// n-ième poll() : Interrupt::poll() ne consulte qu'un passage sur
// kPollInterval (interrupt.cpp:15).
Interrupt after_n_polls(int n) {
  auto reste = std::make_shared<int>(n);
  return Interrupt([reste] {
    if (*reste > 0) { --*reste; return false; }
    return true;
  });
}

}  // namespace

// LA PREMIÈRE ENTRÉE : subtree_modified(owner) > built_at_revision.
// Une SECONDE mise en page sans mutation et à largeur constante ne rebâtit
// AUCUN bloc. C'est le frère exact de web_page_scrolling_does_not_relayout.
TEST(web_paint_reading_mode_a_second_pass_rebuilds_nothing) {
  TroisParagraphes t;
  paint::ReadingModeBuilder b;
  paint::DisplayList l;
  Interrupt none;

  CHECK(b.rebuild(t.doc, 20, none, l) == Halt::Done);
  const uint32_t apres_un = l.blocks_rebuilt_for_tests();
  CHECK(apres_un >= 3u);

  CHECK(b.rebuild(t.doc, 20, none, l) == Halt::Done);
  CHECK_EQ(l.blocks_rebuilt_for_tests(), apres_un);      // RIEN

  // UNE mutation, DEUX blocs rebâtis -- pas quatre. ⚠️ PAS UN SEUL, DEPUIS LA
  // TÂCHE 8 : <body> est TOUJOURS le premier propriétaire de block_owners(),
  // et `Mutation::touch()` marche la chaîne d'ANCÊTRES à chaque mutation
  // (§9) -- <body> est ancêtre de <p2>, donc `subtree_modified(body)` avance
  // lui aussi, et <body> redevient périmé EN MÊME TEMPS que <p2>, même si
  // son propre contenu direct (vide) ne change pas. C'est le prix, mesuré
  // ici, de faire de <body> un propriétaire à part entière (nécessaire pour
  // ne jamais perdre le texte nu d'un document sans balise) : la borne
  // « un bloc rebâti par mutation » devient « au plus deux », body compris.
  {
    dom::Mutation mut(t.doc);
    CHECK(mut.set_attr(t.p2, "id", "cible"));
  }
  CHECK(b.rebuild(t.doc, 20, none, l) == Halt::Done);
  CHECK_EQ(l.blocks_rebuilt_for_tests(), apres_un + 2u);
}

// LA SECONDE ENTRÉE : built_at_cols != cols.
// ⚠️ UN CHANGEMENT DE LARGEUR N'EST PAS UNE MUTATION DU DOM. Piloter la
// reconstruction par un vidage de la liste ferait qu'AUCUNE marque ne serait
// périmée et que rebuild() ne produirait RIEN -- ÉCRAN BLANC AU PREMIER
// REDIMENSIONNEMENT, en production, au J2.
TEST(web_paint_reading_mode_a_width_change_rebuilds_every_block) {
  TroisParagraphes t;
  paint::ReadingModeBuilder b;
  paint::DisplayList l;
  Interrupt none;

  CHECK(b.rebuild(t.doc, 40, none, l) == Halt::Done);
  const uint32_t apres_40 = l.blocks_rebuilt_for_tests();
  const uint32_t h40 = l.height();

  CHECK(b.rebuild(t.doc, 12, none, l) == Halt::Done);
  // TOUT est rebâti : les trois blocs, plus rien de moins.
  CHECK_EQ(l.blocks_rebuilt_for_tests() - apres_40, apres_40);
  // ET LE RÉSULTAT A VRAIMENT CHANGÉ : une reconstruction qui ne replie pas
  // autrement n'est pas une reconstruction.
  CHECK(l.height() > h40);
}

// LA TROISIÈME ENTRÉE : le bloc n'existe pas encore -- et la REPRISE.
// ⚠️ SANS LA REPRISE, un Stop répété ferait RECOMMENCER à chaque tour et le
// document n'avancerait JAMAIS (§5.3 : `une_mise_en_page = true` renvoie au
// sommet de run() dans les deux cas).
//
// ⚠️ LE BRIEF EST FAUX ICI, ET LA COMMANDE QUI LE PROUVE EST DANS LE RAPPORT
// DE TÂCHE. Avec `TroisParagraphes` telle quelle (62 caractères non-espace au
// total, à peine 76 appels à `in.poll()` sur un rebuild() complet à cols=8) et
// `after_n_polls(0)`, `Halt::Stopped` ne peut JAMAIS survenir :
// `Interrupt::poll()` ne consulte sa source qu'un passage sur `kPollInterval`
// = 256 (interrupt.hpp), et 76 < 256 quel que soit le corps de rebuild() --
// MESURÉ avec le rebuild() D'AVANT cette tâche, dont le grain de poll() est
// inchangé. La fixture ci-dessous est donc LOCALE à ce cas et allonge
// SEULEMENT le second paragraphe (100 répétitions de « mot ») pour franchir
// 256 -- après que le premier bloc a fini et s'est estampillé (`partiel >=
// 1u` reste vrai), et avant que les trois soient faits (`h1 == Halt::Stopped`
// devient atteignable). `TroisParagraphes` elle-même n'est PAS touchée : les
// deux cas ci-dessus n'ont besoin d'aucune taille précise.
TEST(web_paint_reading_mode_an_interrupted_rebuild_resumes_where_it_stopped) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId html = mut.create_element("html", {0, 0});
  CHECK(mut.insert_before(doc.root(), html, dom::kNullNode));
  const dom::NodeId head = mut.create_element("head", {0, 0});
  CHECK(mut.insert_before(html, head, dom::kNullNode));
  const dom::NodeId body = mut.create_element("body", {0, 0});
  CHECK(mut.insert_before(html, body, dom::kNullNode));
  auto ajoute = [&](std::string_view texte, size_t at) {
    const dom::NodeId p = mut.create_element("p", {at, at + 3});
    CHECK(mut.insert_before(body, p, dom::kNullNode));
    const dom::NodeId t = mut.create_text(texte, {at + 3, at + 3 + texte.size()});
    CHECK(mut.insert_before(p, t, dom::kNullNode));
    return p;
  };
  ajoute("un deux trois quatre cinq", 0);
  std::string long_p2;
  for (int i = 0; i < 100; ++i) long_p2 += "mot ";
  ajoute(long_p2, 100);
  ajoute("onze douze treize quatorze", 500);

  paint::ReadingModeBuilder b;
  paint::DisplayList l;

  Interrupt coupe = after_n_polls(0);      // s'arme à la première consultation
  const Halt h1 = b.rebuild(doc, 8, coupe, l);
  CHECK(h1 == Halt::Stopped);
  const uint32_t partiel = l.blocks_rebuilt_for_tests();
  CHECK(partiel >= 1u);

  Interrupt none;
  const Halt h2 = b.rebuild(doc, 8, none, l);
  CHECK(h2 == Halt::Done);
  // LA REPRISE, PAS LA REPRISE À ZÉRO : les blocs déjà bâtis portaient leur
  // built_at_revision ET leur built_at_cols, donc ils ne sont pas refaits.
  CHECK(l.blocks_rebuilt_for_tests() - partiel < 3u);

  // ET LE RÉSULTAT EST LE MÊME QU'UNE CONSTRUCTION D'UN SEUL TENANT.
  paint::ReadingModeBuilder b2;
  paint::DisplayList l2;
  Interrupt none2;
  CHECK(b2.rebuild(doc, 8, none2, l2) == Halt::Done);
  REQUIRE_EQ(l.height(), l2.height());
  for (uint32_t y = 0; y < l.height(); ++y) CHECK_EQ(row_text(l, y), row_text(l2, y));
}

// LE DÉFILEMENT, DANS LE CHEMIN DE PRODUCTION : paint() NE REBÂTIT RIEN.
TEST(web_paint_scrolling_an_html_page_rebuilds_nothing) {
  HtmlPage page("<p>un deux trois</p><p>quatre cinq six</p><p>sept huit</p>",
                "utf-8", *parse_url("file:///p.html"));
  Interrupt none;
  CHECK(page.layout(20, none) == Halt::Done);
  const uint32_t apres = page.blocks_rebuilt_for_tests();

  for (uint32_t s = 0; s < 100; ++s) {
    Grid g;
    page.paint(g, s, 5);
  }
  CHECK_EQ(page.blocks_rebuilt_for_tests(), apres);
}

// LE DISCRIMINANT RÉEL DE LA MARQUE : DIFFÉRENTIEL DE BOUT EN BOUT.
// ⚠️ L'assertion 3 d'O4 ne suffit pas seule (§16.1) : liste d'affichage
// PILOTÉE PAR LA MARQUE contre reconstruction COMPLÈTE, comparées ligne pour
// ligne, sur une séquence de mutations aléatoires à GRAINE FIXE. Un échec se
// rejoue depuis sa seule graine.
TEST(web_paint_incremental_matches_a_full_rebuild_under_random_mutations) {
  struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint64_t next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 0x2545F4914F6CDD1Dull; }
    uint32_t below(uint32_t n) { return static_cast<uint32_t>(next() % n); }
  };

  TroisParagraphes t;
  paint::ReadingModeBuilder inc;
  paint::DisplayList incrementale;
  Rng rng(0x5EED2026u);

  for (int tour = 0; tour < 200; ++tour) {
    {
      dom::Mutation mut(t.doc);
      const dom::NodeId cible = (rng.below(3) == 0) ? t.p1 : (rng.below(2) ? t.p2 : t.p3);
      switch (rng.below(3)) {
        case 0: {
          const dom::NodeId e = mut.create_element("b", {0, 0});
          CHECK(mut.insert_before(cible, e, dom::kNullNode));
          const dom::NodeId x = mut.create_text("gras", {0, 4});
          CHECK(mut.insert_before(e, x, dom::kNullNode));
          break;
        }
        case 1: {
          if (const std::optional<dom::NodeId> c = t.doc.first_child(cible)) {
            CHECK(mut.append_data(*c, " mot", {0, 4}) || t.doc.kind(*c) != dom::NodeKind::Text);
          }
          break;
        }
        default: {
          if (const std::optional<dom::NodeId> c = t.doc.first_child(cible)) {
            if (t.doc.next_sibling(*c)) (void)mut.remove(*t.doc.next_sibling(*c));
          }
          break;
        }
      }
    }
    const uint16_t cols = static_cast<uint16_t>(8 + rng.below(40));
    Interrupt none;
    CHECK(inc.rebuild(t.doc, cols, none, incrementale) == Halt::Done);

    paint::ReadingModeBuilder plein;
    paint::DisplayList complete;
    Interrupt none2;
    CHECK(plein.rebuild(t.doc, cols, none2, complete) == Halt::Done);

    if (incrementale.height() != complete.height()) {
      th::fail(__FILE__, __LINE__,
               "graine 0x5EED2026, tour " + std::to_string(tour) + " : hauteurs " +
                   std::to_string(incrementale.height()) + " vs " +
                   std::to_string(complete.height()));
      return;
    }
    for (uint32_t y = 0; y < complete.height(); ++y) {
      if (row_text(incrementale, y) != row_text(complete, y)) {
        th::fail(__FILE__, __LINE__,
                 "graine 0x5EED2026, tour " + std::to_string(tour) + ", rangee " +
                     std::to_string(y) + "\n       incrementale = " +
                     th::show(row_text(incrementale, y)) + "\n       complete     = " +
                     th::show(row_text(complete, y)));
        return;
      }
    }
  }
}

// ----------------------------------------------------------------------------
// LE CONSTAT DE LA TÂCHE 1, ASSIGNÉ ICI (progress.md : « A CARRIER DANS LE
// DISPATCH DE LA TÂCHE 7 »). Sous une rafale CONTINUE de `Stop` -- un pair qui
// ne ferme jamais le socket --, `renderer.cpp:451-462` documentait que le
// document PIÉTINE sans jamais converger, chaque tentative recommençant de
// zéro, et renvoyait la reprise incrémentale à cette tâche.
// ----------------------------------------------------------------------------

// UNE RAFALE CONTINUE : L'INTERRUPT EST ARMÉE À CHAQUE APPEL, EXACTEMENT
// COMME renderer.cpp:435 (interrupt_->reset() avant CHAQUE layout()) suivi
// d'un pair qui envoie un `Stop` avant que la passe suivante ait fini --
// after_n_polls(0) modélise le pire cas : la toute première consultation de
// la source (au 256ᵉ poll(), interrupt.hpp:kPollInterval) trouve déjà un
// `Stop` en attente.
//
// ⚠️ TroisParagraphes NE SUFFIT PAS ICI, ET C'EST MESURÉ (même commande que
// la déviation du cas de reprise, ci-dessus) : à peine 76 appels à poll()
// pour un rebuild() complet, jamais 256 -- l'interruption ne se
// déclencherait JAMAIS et ce cas passerait au vert sans avoir rien exercé.
// QUARANTE petits paragraphes (24 caractères non-espace chacun) : plusieurs
// blocs, aucun ne dépassant lui seul le budget d'un poll -- MESURÉ : 5 tours
// pour converger, les 40 blocs rebâtis, jamais plus. Ce cas exerce donc la
// reprise INTER-blocs ; le cas suivant, avec un unique bloc plus grand
// qu'un budget de poll, exerce la reprise INTRA-bloc (tour de correction 1).
TEST(web_paint_reading_mode_a_continuous_burst_of_stop_still_converges) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId html = mut.create_element("html", {0, 0});
  CHECK(mut.insert_before(doc.root(), html, dom::kNullNode));
  const dom::NodeId head = mut.create_element("head", {0, 0});
  CHECK(mut.insert_before(html, head, dom::kNullNode));
  const dom::NodeId body = mut.create_element("body", {0, 0});
  CHECK(mut.insert_before(html, body, dom::kNullNode));
  constexpr int kParagraphes = 40;
  size_t at = 0;
  for (int i = 0; i < kParagraphes; ++i) {
    const dom::NodeId p = mut.create_element("p", {at, at + 3});
    CHECK(mut.insert_before(body, p, dom::kNullNode));
    const std::string texte = "mot mot mot mot mot mot mot mot";  // 8 mots, 24 non-espace
    const dom::NodeId t = mut.create_text(texte, {at + 3, at + 3 + texte.size()});
    CHECK(mut.insert_before(p, t, dom::kNullNode));
    at += texte.size() + 3;
  }

  paint::ReadingModeBuilder b;
  paint::DisplayList l;

  uint32_t tours = 0;
  Halt h = Halt::Stopped;
  while (h == Halt::Stopped) {
    ++tours;
    // GARDE-FOU DU CAS LUI-MÊME, PAS DU MOTEUR : si la reprise ne convergeait
    // pas, ce serait une boucle infinie sur un in.poll() qui progresse
    // toujours -- Interrupt ne peut rien y faire (§14.1) -- donc CE cas
    // doit s'arrêter tout seul et rougir sur une ASSERTION plutôt que sur le
    // superviseur de délai. 1000 est très généreux : 5 tours suffisent.
    REQUIRE(tours < 1000u);
    Interrupt coupe = after_n_polls(0);   // s'arme à la première consultation, CHAQUE tour
    h = b.rebuild(doc, 8, coupe, l);
  }
  CHECK(h == Halt::Done);
  // ET LA CONVERGENCE EST RAPIDE, PAS SEULEMENT BORNÉE : loin des 1000 tours
  // du garde-fou, et loin aussi des 40 tours qu'une reprise qui ne ferait
  // qu'UN SEUL bloc de progrès par tour donnerait au pire.
  CHECK(tours < 10u);

  paint::ReadingModeBuilder plein;
  paint::DisplayList complete;
  Interrupt libre;
  CHECK(plein.rebuild(doc, 8, libre, complete) == Halt::Done);
  REQUIRE_EQ(l.height(), complete.height());
  for (uint32_t y = 0; y < l.height(); ++y) CHECK_EQ(row_text(l, y), row_text(complete, y));
}

// LE CONTRE-EXEMPLE DU RELECTEUR, TOUR DE CORRECTION 1 : UN SEUL PARAGRAPHE
// ORDINAIRE, PAS DE BALISE EXOTIQUE. 80 mots (~395 octets, largement plus que
// les 256 non-espace de kPollInterval) dans un unique <p> : avant ce tour de
// correction, ce cas ne convergeait JAMAIS sous after_n_polls(0) recréée à
// chaque tentative -- MESURÉ, 5000 tours, toujours Halt::Stopped,
// blocks_rebuilt_for_tests() == 0 -- parce que le rassemblement de CE bloc
// (gather(), à l'époque) dépassait à lui seul le budget d'un poll, et
// recommençait de zéro à chaque tentative sans qu'aucune estampille ne s'en
// souvienne. `en_cours_` (reading_mode.hpp) ferme ce trou : le rassemblement
// ET le repli d'un bloc encore périmé reprennent exactement où ils se sont
// arrêtés -- le nœud texte, l'octet, la rangée -- au lieu de tout refaire.
// MESURÉ APRÈS CE TOUR DE CORRECTION : converge en 2 tours.
TEST(web_paint_reading_mode_an_ordinary_paragraph_survives_a_continuous_burst) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId html = mut.create_element("html", {0, 0});
  CHECK(mut.insert_before(doc.root(), html, dom::kNullNode));
  const dom::NodeId head = mut.create_element("head", {0, 0});
  CHECK(mut.insert_before(html, head, dom::kNullNode));
  const dom::NodeId body = mut.create_element("body", {0, 0});
  CHECK(mut.insert_before(html, body, dom::kNullNode));

  // UN TEXTE ORDINAIRE, PAS UNE RÉPÉTITION DÉGÉNÉRÉE D'UN SEUL MOT : vingt
  // mots français distincts, répétés en boucle jusqu'à quatre-vingts --
  // exactement la forme du contre-exemple du relecteur.
  static const char* kMots[] = {"le",    "chat",     "noir",  "dort",       "sur",
                                "le",    "tapis",    "rouge", "pendant",    "que",
                                "la",    "pluie",    "tombe", "doucement",  "sur",
                                "le",    "toit",     "de",    "la",         "maison"};
  std::string texte;
  for (int i = 0; i < 80; ++i) {
    if (i) texte += ' ';
    texte += kMots[i % 20];
  }
  const dom::NodeId p = mut.create_element("p", {0, 3});
  CHECK(mut.insert_before(body, p, dom::kNullNode));
  const dom::NodeId t = mut.create_text(texte, {3, 3 + texte.size()});
  CHECK(mut.insert_before(p, t, dom::kNullNode));

  paint::ReadingModeBuilder b;
  paint::DisplayList l;

  uint32_t tours = 0;
  Halt h = Halt::Stopped;
  while (h == Halt::Stopped) {
    ++tours;
    // 200, PAS 1000 : ce cas doit rougir vite s'il régresse. La reprise
    // inter-blocs (cas précédent) garde 1000 parce qu'elle borne un nombre
    // de blocs ; celui-ci porte sur UN SEUL bloc, et 2 tours suffisent.
    REQUIRE(tours < 200u);
    Interrupt coupe = after_n_polls(0);   // s'arme à la première consultation, CHAQUE tour
    h = b.rebuild(doc, 30, coupe, l);
  }
  CHECK(h == Halt::Done);
  CHECK(tours < 10u);
  // 2, PAS 1, DEPUIS LA TÂCHE 8 : <body> compte comme un bloc rebâti en plus
  // du <p> unique.
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(2));

  paint::ReadingModeBuilder plein;
  paint::DisplayList complete;
  Interrupt libre;
  CHECK(plein.rebuild(doc, 30, libre, complete) == Halt::Done);
  REQUIRE_EQ(l.height(), complete.height());
  for (uint32_t y = 0; y < l.height(); ++y) CHECK_EQ(row_text(l, y), row_text(complete, y));
}

// ----------------------------------------------------------------------------
// LE MODE LECTURE COMPLET (tâche 8) : h1-h6, listes, blockquote, pre, hr,
// br, emphase -- la table du §10.3 en entier.
// ----------------------------------------------------------------------------

// h1..h6 -- GRAS, et un filet PLEINE LARGEUR sous h1 et h2 SEULEMENT.
TEST(web_paint_reading_mode_headings_are_bold_and_h1_h2_get_a_rule) {
  // ⚠️ LA FIXTURE N'AVAIT AUCUN `<h2>`, ET LA MOITIÉ « h2 » DU NOM EST LA SEULE
  // QUI DISTINGUE LA RÈGLE DU §10.3 D'UN SIMPLE « LE PREMIER TITRE ». Établi
  // par mutation : `rule_under = (nom == "h1")` -- seul le golden `titres`
  // mordait, et ce cas-ci, celui qu'un lecteur ouvre pour comprendre la
  // règle, restait vert.
  Lu l("<h1>Titre</h1><p>corps</p><h2>Moyen</h2><p>milieu</p><h3>Petit</h3><p>fin</p>", 10);
  CHECK_EQ(row_text(l.list(), 0), std::string("Titre"));
  CHECK_EQ(row_text(l.list(), 1), std::string("\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80"));   // dix U+2500
  CHECK_EQ(row_text(l.list(), 2), std::string(""));               // l'interligne
  CHECK_EQ(row_text(l.list(), 3), std::string("corps"));
  CHECK_EQ(row_text(l.list(), 4), std::string(""));
  CHECK_EQ(row_text(l.list(), 5), std::string("Moyen"));
  // h2 : UN FILET, comme h1 -- c'est la moitié de la règle que la fixture
  // n'exerçait pas.
  CHECK_EQ(row_text(l.list(), 6), std::string("\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80"));
  CHECK_EQ(row_text(l.list(), 7), std::string(""));
  CHECK_EQ(row_text(l.list(), 8), std::string("milieu"));
  CHECK_EQ(row_text(l.list(), 9), std::string(""));
  CHECK_EQ(row_text(l.list(), 10), std::string("Petit"));         // h3 : PAS de filet
  CHECK_EQ(row_text(l.list(), 11), std::string(""));
  CHECK_EQ(row_text(l.list(), 12), std::string("fin"));

  CHECK((attrs_at(l.list(), 0, 0) & sshos::attr::Bold) != 0);
  CHECK((attrs_at(l.list(), 5, 0) & sshos::attr::Bold) != 0);
  CHECK((attrs_at(l.list(), 10, 0) & sshos::attr::Bold) != 0);
  CHECK((attrs_at(l.list(), 3, 0) & sshos::attr::Bold) == 0);
}

// ul/ol -- le marqueur, le retrait de 2, ET LE RETRAIT SUSPENDU sur les
// rangées de continuation. C'est le retrait suspendu qui fait la différence
// entre une liste et un pavé.
//
// ⚠️ LE BRIEF EST FAUX ICI, ET LA PREUVE EST ARITHMÉTIQUE, PAS UNE
// PRÉFÉRENCE D'IMPLÉMENTATION. À 12 colonnes et un marqueur « • » (2
// colonnes), le budget de contenu du repli GREEDY sur frontière de mots est
// UNIQUE -- 10 colonnes, sur la PREMIÈRE rangée COMME sur les suivantes,
// puisque le retrait suspendu réserve exactement la largeur du marqueur, ni
// plus ni moins. Le brief demandait « alpha » seul en tête (5 caractères,
// alors que 10 tiennent) PUIS « beta gamma » entier en continuation (10
// caractères) : les DEUX affirmations ne peuvent pas être vraies à la fois
// sous un budget UNIQUE -- si 10 colonnes suffisent à « beta gamma », elles
// suffisent tout autant à « alpha beta » (exactement 10 aussi), qui aurait
// donc dû rester sur la première rangée. Aucune valeur de `cols` ne
// réconcilie les deux (contrairement au cas de la citation, ci-dessous,
// réglé par un ajustement d'UNE colonne) : la première moitié exige un
// budget STRICTEMENT inférieur à 10, la seconde un budget d'AU MOINS 10.
// Vérifié par calcul avant d'écrire ce commentaire. La sortie ci-dessous est
// celle d'un repli greedy correct et cohérent -- « alpha beta » tient
// exactement dans les 10 colonnes disponibles, et ne se replie qu'à
// « gamma » -- pas une régénération aveugle depuis le programme (piège des
// goldens, § consignes de la tâche) : elle reste justifiable à la lecture,
// au même calcul que celui qui précède.
TEST(web_paint_reading_mode_a_list_hangs_its_continuation_rows) {
  Lu l("<ul><li>alpha beta gamma</li><li>court</li></ul>", 12);
  CHECK_EQ(row_text(l.list(), 0), std::string("\xe2\x80\xa2 alpha beta"));  // « • alpha beta »
  CHECK_EQ(row_text(l.list(), 1), std::string("  gamma"));                 // SUSPENDU
  CHECK_EQ(row_text(l.list(), 2), std::string("\xe2\x80\xa2 court"));

  Lu o("<ol><li>un</li><li>deux</li><li>trois</li></ol>", 12);
  CHECK_EQ(row_text(o.list(), 0), std::string("1. un"));
  CHECK_EQ(row_text(o.list(), 1), std::string("2. deux"));
  CHECK_EQ(row_text(o.list(), 2), std::string("3. trois"));
}

// L'IMBRICATION AJOUTE 2 PAR NIVEAU, et n'ouvre PAS de ligne blanche à
// l'intérieur de la liste (troisième clause de la règle de l'interligne).
TEST(web_paint_reading_mode_a_nested_list_indents_by_two_more) {
  Lu l("<p>avant</p><ul><li>a<ul><li>b</li></ul></li><li>c</li></ul><p>apres</p>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("avant"));
  CHECK_EQ(row_text(l.list(), 1), std::string(""));                  // avant la liste
  CHECK_EQ(row_text(l.list(), 2), std::string("\xe2\x80\xa2 a"));
  CHECK_EQ(row_text(l.list(), 3), std::string("  \xe2\x80\xa2 b"));  // PAS de blanche
  CHECK_EQ(row_text(l.list(), 4), std::string("\xe2\x80\xa2 c"));
  CHECK_EQ(row_text(l.list(), 5), std::string(""));                  // avant le <p>
  CHECK_EQ(row_text(l.list(), 6), std::string("apres"));
}

// blockquote -- retrait de 2 et préfixe « │ » sur CHAQUE rangée, pas seulement
// la première : une citation dont seule la première ligne est marquée se
// confond avec un paragraphe indenté.
// ⚠️ 15, PAS 14 (brief), ET C'EST UNE CORRECTION, PAS UN GOÛT. À 14 colonnes
// la décoration (deux d'indentation, « │ » et son espace) prend 4 colonnes,
// laissant un budget de contenu de 10 -- où « alpha beta » (exactement 10)
// tient, mais « gamma delta » (exactement 11) déborde d'UN caractère et se
// replie en « gamma » / « delta » sur DEUX rangées, pas une : le brief
// demandait « gamma delta » entier sur une seule rangée de continuation
// SANS jamais vérifier que 11 > 10. À 15 colonnes, le budget de contenu
// passe à 11, où les DEUX moitiés (10 puis 11) tiennent chacune sur sa
// propre rangée -- vérifié par calcul avant d'écrire ce commentaire, pas
// par essai-erreur sur la sortie du programme (piège des goldens, §
// consignes de la tâche).
TEST(web_paint_reading_mode_a_blockquote_prefixes_every_row) {
  Lu l("<blockquote>alpha beta gamma delta</blockquote>", 15);
  CHECK_EQ(row_text(l.list(), 0), std::string("  \xe2\x94\x82 alpha beta"));
  CHECK_EQ(row_text(l.list(), 1), std::string("  \xe2\x94\x82 gamma delta"));
}

// pre -- VERBATIM, replié BRUTALEMENT à la colonne, JAMAIS TRONQUÉ.
// ⚠️ « jamais tronqué » est la moitié qui compte : le mode lecture ne perd
// jamais de contenu (question ouverte n° 4 du §18).
TEST(web_paint_reading_mode_pre_keeps_its_spaces_and_never_truncates) {
  Lu l("<pre>  deux espaces\nabcdefghij</pre>", 6);
  CHECK_EQ(row_text(l.list(), 0), std::string("  deux"));
  CHECK_EQ(row_text(l.list(), 1), std::string(" espac"));
  CHECK_EQ(row_text(l.list(), 2), std::string("es"));
  CHECK_EQ(row_text(l.list(), 3), std::string("abcdef"));
  CHECK_EQ(row_text(l.list(), 4), std::string("ghij"));

  // LA TABULATION va au multiple de 8 suivant -- une cellule portant un \t
  // serait invisible ET insélectionnable (char_width('\t') == 0).
  Lu t("<pre>a\tb</pre>", 20);
  CHECK_EQ(row_text(t.list(), 0), std::string("a       b"));
}

// br FORCE une rangée ; hr en REMPLIT une.
TEST(web_paint_reading_mode_br_forces_a_row_and_hr_fills_one) {
  Lu l("<p>a<br>b</p><hr><p>c</p>", 4);
  CHECK_EQ(row_text(l.list(), 0), std::string("a"));
  CHECK_EQ(row_text(l.list(), 1), std::string("b"));
  CHECK_EQ(row_text(l.list(), 2), std::string(""));
  CHECK_EQ(row_text(l.list(), 3),
           std::string("\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"));
  CHECK_EQ(row_text(l.list(), 4), std::string(""));
  CHECK_EQ(row_text(l.list(), 5), std::string("c"));
}

// L'EMPHASE, ET LE CHOIX DE `Reverse` POUR `code`.
// ⚠️ Reverse est LE SEUL attribut d'attr:: qui reste lisible sur TOUTES les
// profondeurs, Mono16 comprise, sans dépendre d'une couleur. `Dim` dirait
// « moins important », l'exact contraire de ce que du code veut dire.
TEST(web_paint_reading_mode_inline_styles_land_on_the_right_columns) {
  Lu l("<p>a<em>b</em><strong>c</strong><code>d</code><a href=\"x\">e</a>f</p>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("abcdef"));
  CHECK_EQ(attrs_at(l.list(), 0, 0), uint16_t(0));
  CHECK_EQ(attrs_at(l.list(), 0, 1), sshos::attr::Italic);
  CHECK_EQ(attrs_at(l.list(), 0, 2), sshos::attr::Bold);
  CHECK_EQ(attrs_at(l.list(), 0, 3), sshos::attr::Reverse);
  CHECK_EQ(attrs_at(l.list(), 0, 4), sshos::attr::Underline);
  CHECK_EQ(attrs_at(l.list(), 0, 5), uint16_t(0));

  // LES ATTRIBUTS S'ACCUMULENT en descendant l'arbre : c'est ce que la cascade
  // fera au J4, obtenu ici par un OU sur les bits en descendant.
  Lu n("<p><a href=\"x\"><strong>g</strong></a></p>", 20);
  CHECK_EQ(attrs_at(n.list(), 0, 0),
           uint16_t(sshos::attr::Underline | sshos::attr::Bold));

  // LE NŒUD EST CELUI DU TEXTE, et link_at() remontera parent() jusqu'à
  // l'ancre -- c'est ce qui rend cliquable le <strong> DANS un <a> (§12).
  const dom::NodeId sous = n.list().node_at(0, 0);
  CHECK(sous.valid());
  CHECK(n.doc().kind(sous) == dom::NodeKind::Text);
}

// LES ESPACES SONT RÉDUITS PARTOUT SAUF DANS <pre> -- c'est la règle CSS
// `white-space: normal`, appliquée ici PAR ÉLÉMENT faute de cascade.
TEST(web_paint_reading_mode_collapses_whitespace_outside_pre) {
  Lu l("<p>  a \n\t b  </p>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("a b"));
}

// CE QUI NE PEINT RIEN : <head> et ses enfants, <style>, <title>, les
// commentaires, le DOCTYPE.
TEST(web_paint_reading_mode_head_and_comments_paint_nothing) {
  Lu l("<!DOCTYPE html><title>T</title><style>p{}</style><!-- x --><p>seul</p>", 20);
  CHECK_EQ(l.list().height(), uint32_t(2));   // « seul » + son interligne de fin
  CHECK_EQ(row_text(l.list(), 0), std::string("seul"));
}

// ⚠️ CE N'EST PAS source.substr(a, b-a) : sur « <b>gras</b> » text_in_range()
// rend « gras », JAMAIS la balise, et les références de caractères y sont
// DÉJÀ résolues.
TEST(web_paint_text_in_range_skips_the_tags) {
  const std::string src = "<p>du <b>gras</b> ici &amp; la</p>";
  Lu l(src, 40);
  CHECK_EQ(l.list().text_in_range(0, src.size()), std::string("du gras ici & la"));
}

// LES COLONNES DE DÉCORATION N'ONT PAS DE SOURCE. Une puce, un préfixe de
// citation ou un filet ne SONT PAS dans le document : les rendre
// sélectionnables mettrait « • » et « │ » dans le presse-papiers.
TEST(web_paint_source_at_returns_nothing_on_a_decoration_column) {
  Lu l("<ul><li>texte</li></ul>", 20);
  CHECK(l.list().source_at(0, 0) == std::nullopt);   // la puce
  CHECK(l.list().source_at(1, 0) == std::nullopt);   // son espace
  CHECK(l.list().source_at(2, 0) != std::nullopt);   // le « t » de texte
}

// LE REPLI À TOUTES LES LARGEURS, PLANCHER COMPRIS : rien ne boucle, rien ne
// disparaît, et le contenu revient toujours entier par text_in_range().
TEST(web_paint_reading_mode_wraps_at_every_width_down_to_the_floor) {
  const std::string src =
      "<h1>T</h1><ul><li>alpha beta</li></ul><blockquote>gamma</blockquote>"
      "<pre>delta</pre><p>epsilon zeta</p>";
  for (uint16_t cols = 1; cols <= 24; ++cols) {
    Lu l(src, cols);
    CHECK(l.list().height() > 0);
    const std::string tout = l.list().text_in_range(0, src.size());
    // AUCUN CONTENU PERDU, à aucune largeur -- y compris au plancher, où le
    // retrait d'une citation est plus large que la rangée.
    CHECK(tout.find("alpha") != std::string::npos);
    CHECK(tout.find("delta") != std::string::npos);
    CHECK(tout.find("zeta") != std::string::npos);
  }
}

// ----------------------------------------------------------------------------
// TOUR DE CORRECTION 1 : L'ORDRE DU TEXTE NU DANS UN CONTENEUR MIXTE.
// ----------------------------------------------------------------------------

// ⚠️ LE DÉFAUT IMPORTANT DU TOUR DE CORRECTION 1, HÉRITÉ TEL QUEL DU
// PSEUDOCODE DU BRIEF (comme les trois Critical de la tâche 2) : block_owners()
// ne traitait QUE les éléments comme propriétaires de bloc, jamais le texte
// nu. `<body>hello<p>world</p>bye</body>` faisait donc gather() par <body>
// lui-même sur TOUT son contenu en ligne direct -- « hello » ET « bye »
// CONCATÉNÉS SANS SÉPARATEUR, et affichés AVANT <p>world</p> puisque <body>
// est TOUJOURS le premier propriétaire de la liste. Peint « hellobye » /
// « world » au lieu de « hello » / « world » / « bye » -- un texte qui
// change d'ordre à l'écran, le pire défaut possible pour un mode lecture.
TEST(web_paint_reading_mode_bare_text_around_a_block_keeps_its_order) {
  Lu l("hello<p>world</p>bye", 40);
  CHECK_EQ(row_text(l.list(), 0), std::string("hello"));
  CHECK_EQ(row_text(l.list(), 1), std::string(""));
  CHECK_EQ(row_text(l.list(), 2), std::string("world"));
  CHECK_EQ(row_text(l.list(), 3), std::string(""));
  CHECK_EQ(row_text(l.list(), 4), std::string("bye"));
}

// LE MÊME DÉFAUT, EN LIGNE PLUTÔT QU'AU FIL DU TEXTE NU : un élément en ligne
// directement sous <body>, entre deux blocs, doit garder sa place et son
// style -- pas seulement un nœud Texte.
TEST(web_paint_reading_mode_bare_inline_content_around_a_block_keeps_its_order) {
  Lu l("<em>hello</em><p>world</p><strong>bye</strong>", 40);
  CHECK_EQ(row_text(l.list(), 0), std::string("hello"));
  CHECK((attrs_at(l.list(), 0, 0) & sshos::attr::Italic) != 0);
  CHECK_EQ(row_text(l.list(), 2), std::string("world"));
  CHECK_EQ(row_text(l.list(), 4), std::string("bye"));
  CHECK((attrs_at(l.list(), 4, 0) & sshos::attr::Bold) != 0);
}

// UN ÉLÉMENT INCONNU EST UN CONTENEUR TRANSPARENT : SON TEXTE RESTE DANS LA
// PHRASE, À SA PLACE.
//
// ⚠️ CE CAS DISAIT L'INVERSE DE SON PROPRE NOM, ET LE GOLDEN AVEC LUI. Il
// s'appelait déjà `..._does_not_split_its_paragraph`, et son corps épinglait
// « Un debut une fin. » / rangée vide / « x » -- c'est-à-dire le contenu de
// l'élément RETIRÉ de la phrase et réémis deux rangées plus bas. Ce n'est pas
// « ne pas scinder », c'est DÉPLACER DU TEXTE. Le golden
// web_lecture_emphase gravait le même déplacement, sur une fixture qui écrit
// pourtant en toutes lettres « Un element inconnu est un conteneur
// transparent. » -- une fixture qui contient sa propre réfutation.
//
// Le §7.4 règle 5 de la spec dit « conteneur transparent » ; la table du §10.3
// range l'inconnu avec `p` et `div`. Ni l'une ni l'autre lecture ne produisait
// le texte du golden : en conteneur transparent la phrase reste entière, en
// bloc on obtient trois blocs DANS L'ORDRE DU DOCUMENT. Jamais la phrase
// recousue puis son milieu rejeté en fin.
TEST(web_paint_reading_mode_an_unknown_element_stays_inside_its_paragraph) {
  Lu l("<p>Un debut <inconnu>x</inconnu> une fin.</p>", 40);
  CHECK_EQ(row_text(l.list(), 0), std::string("Un debut x une fin."));
  CHECK_EQ(l.list().height(), uint32_t(2));   // la phrase, puis la rangée de fin
}

// LA MOITIÉ QUI COMPTE AUTANT : LE PREMIER CRITICAL DE LA REVUE FINALE.
// `is_inline_name()` était une LISTE POSITIVE DE QUINZE NOMS ; tout le reste
// devenait un bloc. `cite small sup sub mark abbr q u del time var label` --
// du HTML de tous les jours -- voyaient leur texte RETIRÉ de la phrase et
// réémis en paragraphe orphelin. `<p>Voir <cite>Le Monde</cite> du 3 mai.</p>`
// rendait « Voir du 3 mai. » puis « Le Monde » : une phrase française
// GRAMMATICALE dont un mot a disparu, et rien à l'écran ne le signale.
TEST(web_paint_reading_mode_sentence_level_elements_never_leave_their_sentence) {
  {
    Lu l("<p>Voir <cite>Le Monde</cite> du 3 mai.</p>", 60);
    CHECK_EQ(row_text(l.list(), 0), std::string("Voir Le Monde du 3 mai."));
    CHECK_EQ(l.list().height(), uint32_t(2));
  }
  {
    Lu l("<p>Le <time>3 mai</time> il a dit <q>bonjour</q> tout <small>bas</small>.</p>", 60);
    CHECK_EQ(row_text(l.list(), 0), std::string("Le 3 mai il a dit bonjour tout bas."));
  }
  {
    Lu l("<p>La <abbr>SNCF</abbr> annonce un retard de 10<sup>e</sup> minutes.</p>", 70);
    CHECK_EQ(row_text(l.list(), 0), std::string("La SNCF annonce un retard de 10e minutes."));
  }
  {
    // ET LE TITRE NE PERD PLUS SON SIGLE -- la dépêche ordinaire de la revue.
    Lu l("<h1>Greve a la <abbr>SNCF</abbr></h1>", 60);
    CHECK_EQ(row_text(l.list(), 0), std::string("Greve a la SNCF"));
  }
  {
    // LE TÉMOIN NÉGATIF : un vrai bloc, lui, scinde toujours.
    Lu l("<p>avant<div>bloc</div>apres</p>", 60);
    CHECK_EQ(row_text(l.list(), 0), std::string("avant"));
    CHECK_EQ(row_text(l.list(), 2), std::string("bloc"));
    CHECK_EQ(row_text(l.list(), 4), std::string("apres"));
  }
}

// LE SECOND CRITICAL DE LA REVUE FINALE : LE DÉFAUT « hellobye » ÉTAIT INTACT
// UN CRAN D'IMBRICATION EN LIGNE PLUS BAS.
//
// `a_un_enfant_de_bloc()` ne regardait QUE les enfants directs ; `block_owners()`,
// lui, descendait dans TOUT élément non écarté et y scindait des courses. Dès
// qu'un élément EN LIGNE contenait un bloc ET du texte nu, le conteneur
// extérieur se croyait PUR, semait ses enfants et rassemblait « hello »+« bye »
// -- pendant que les mêmes courses avaient DÉJÀ leur propre propriétaire.
// Rendu mesuré : « hellobye » / « hello » / « world » / « bye ». C'est mot pour
// mot le défaut que 223ef50 croyait avoir fermé, avec un `<span>` autour.
TEST(web_paint_reading_mode_an_inline_wrapper_around_a_block_keeps_the_order) {
  Lu l("<div><span>hello<p>world</p>bye</span></div>", 40);
  CHECK_EQ(row_text(l.list(), 0), std::string("hello"));
  CHECK_EQ(row_text(l.list(), 1), std::string(""));
  CHECK_EQ(row_text(l.list(), 2), std::string("world"));
  CHECK_EQ(row_text(l.list(), 3), std::string(""));
  CHECK_EQ(row_text(l.list(), 4), std::string("bye"));
  // ⚠️ ET LA SÉLECTION HÉRITAIT DU DOUBLON : `text_in_range` rendait
  // « hellobyehelloworldbye ». Un utilisateur qui copiait la page copiait le
  // fragment deux fois. C'est l'assertion qui vérifie le DÉGÂT et non le
  // symptôme -- un cas qui ne regarderait que les rangées laisserait passer
  // une liste d'affichage dont le CONTENU est doublé hors écran.
  const std::string src = "<div><span>hello<p>world</p>bye</span></div>";
  CHECK_EQ(l.list().text_in_range(0, src.size()), std::string("helloworldbye"));
}

// LA FORME HTML5 LA PLUS COURANTE QUI LE DÉCLENCHE : LE LIEN-CARTE. `<a>` a le
// droit d'envelopper du contenu de flux -- c'est ce que fait tout blog et
// toute boutique bâtis en cartes cliquables.
TEST(web_paint_reading_mode_a_card_link_around_a_heading_keeps_the_order) {
  Lu l("<a href=\"/x\">Titre du lien<h2>Un titre</h2>Suite du lien</a>", 40);
  CHECK_EQ(row_text(l.list(), 0), std::string("Titre du lien"));
  // LE TEXTE DU LIEN GARDE SON SOULIGNÉ, même si son propriétaire est
  // désormais un nœud sous le `<a>` et non le `<a>` lui-même : le style se
  // remonte, faute de pouvoir se descendre.
  CHECK((attrs_at(l.list(), 0, 0) & sshos::attr::Underline) != 0);
  bool titre = false, suite = false;
  size_t rang_titre = 0, rang_suite = 0;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    if (row_text(l.list(), y) == "Un titre") { titre = true; rang_titre = y; }
    if (row_text(l.list(), y) == "Suite du lien") { suite = true; rang_suite = y; }
  }
  CHECK(titre);
  CHECK(suite);
  CHECK(rang_titre < rang_suite);   // l'ordre du document, pas celui de la pile
  // ET « Titre du lien » N'APPARAÎT QU'UNE FOIS.
  size_t vues = 0;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    if (row_text(l.list(), y) == "Titre du lien") ++vues;
  }
  CHECK_EQ(vues, size_t(1));
}

// UNE LISTE « LÂCHE », INDENTÉE À LA MAIN -- la sortie de tout générateur
// Markdown. Le premier enfant du `<li>` est le "\n  " qui précède son contenu :
// la chaîne de délégation lui remettait le marqueur, et la rangée de marqueur
// seul le peignait tout court. Rendu mesuré : « • » / rangée vide /
// «   Alpha ». La même liste COLLÉE était correcte -- et c'est la seule forme
// que les cas de la tâche 12 et le §4 de verif_navigateur.py exerçaient.
TEST(web_paint_reading_mode_an_indented_list_keeps_its_bullet_on_the_text) {
  Lu l("<ul>\n  <li>\n    <p>Alpha</p>\n  </li>\n  <li>\n    <p>Beta</p>\n  </li>\n</ul>", 40);
  bool alpha = false, beta = false, puce_seule = false;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    const std::string t = row_text(l.list(), y);
    if (t == "\xe2\x80\xa2 Alpha") alpha = true;
    if (t == "\xe2\x80\xa2 Beta") beta = true;
    if (t == "\xe2\x80\xa2") puce_seule = true;   // la puce orpheline du défaut
  }
  CHECK(alpha);
  CHECK(beta);
  CHECK(!puce_seule);
  // LE TÉMOIN : la même liste COLLÉE rend exactement la même chose.
  Lu collee("<ul><li><p>Alpha</p></li><li><p>Beta</p></li></ul>", 40);
  CHECK_EQ(row_text(l.list(), 1), row_text(collee.list(), 1));
}

// UN `<ol>` LONG N'EST PLUS QUADRATIQUE. Le rang d'un `<li>` se recalculait en
// parcourant tous les frères précédents, une fois par `<li>` et À CHAQUE
// reconstruction : mesuré par la revue finale, 8 000 `<li>` coûtaient
// 2 744,7 ms de reconstruction seule contre 46,7 ms pour le `<ul>` témoin --
// et chaque redimensionnement d'une fenêtre affichant un index les repayait.
//
// ⚠️ IL ASSERTE DES PAS DE PARCOURS, PAS DES MILLISECONDES : la marge d'un
// CHECK de délai ne tiendrait pas sous ASan, et le compteur mesure le dégât
// lui-même. 2 000 `<li>` : 2 000 pas après, 2 000 000 avant.
TEST(web_paint_reading_mode_a_long_ordered_list_is_not_quadratic) {
  std::string src = "<ol>";
  for (int i = 0; i < 2000; ++i) src += "<li>x</li>";
  src += "</ol>";
  Lu l(src, 40);
  CHECK(l.rank_steps() < size_t(6000));
  CHECK(size_t(2000) * 2000 / 2 > size_t(6000));   // le témoin du seuil
  // ET LA NUMÉROTATION RESTE JUSTE, aux deux bouts.
  bool un = false, deux_mille = false;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    if (row_text(l.list(), y) == "1. x") un = true;
    if (row_text(l.list(), y) == "2000. x") deux_mille = true;
  }
  CHECK(un);
  CHECK(deux_mille);
}

// LE CONTENU D'UNE CITATION RESTE VISIBLE SOUS 5 COLONNES.
// `HtmlPage::paint()` s'arrête à `cols` ; la décoration, elle, se posait sans
// plafond. La gouttière `  │ ` occupait donc TOUTE la rangée et le contenu,
// placé après elle, n'était JAMAIS peint -- mesuré : à 3 et à 4 colonnes,
// six rangées `  │` et ZÉRO caractère de contenu, pendant que le commentaire
// de continuer_repli() affirmait « rien ne se perd ».
// ⚠️ IL PASSE PAR LA GRILLE PEINTE, ET C'EST LA MOITIÉ QUI COMPTE : la
// troncature n'est pas dans la liste d'affichage, elle est dans
// `HtmlPage::paint()` (`if (x + w > cols_) break;`). Un cas qui lirait
// `DisplayList::row()` verrait le contenu et resterait VERT pendant que
// l'écran, lui, ne montre rien -- vérifié en retirant la garde.
TEST(web_paint_reading_mode_a_quote_keeps_a_column_for_its_content) {
  for (uint16_t cols : {uint16_t(3), uint16_t(4), uint16_t(5), uint16_t(8)}) {
    HtmlPage page("<blockquote>abc def</blockquote>", "utf-8",
                  *parse_url("file:///q.html"));
    Interrupt none;
    CHECK(page.layout(cols, none) == Halt::Done);
    Grid g;
    page.paint(g, 0, 12);
    std::string tout;
    for (const WireRow& r : g.rows_data) {
      for (const WireRun& run : r.runs) {
        for (uint16_t k = 0; k < run.count; ++k) tout += sshos::encode_utf8(run.ch);
      }
    }
    bool vu = false;
    for (const char c : tout) {
      if (c == 'a' || c == 'b' || c == 'c' || c == 'd' || c == 'e' || c == 'f') vu = true;
    }
    CHECK(vu);
  }
}

// LE FILET NE PERCE PLUS LA GOUTTIÈRE D'UNE CITATION. Les deux filets (<hr> et
// celui sous h1/h2) s'écrivaient `for (x = 0; x < cols; ++x)`, sans
// `ctx.indent` ni `ctx.prefix` : dans un `<blockquote>`, la gouttière `│`
// s'interrompait et le filet SORTAIT de la citation.
TEST(web_paint_reading_mode_a_rule_stays_inside_its_quote) {
  Lu l("<blockquote><h1>Titre cite</h1><p>corps</p><hr></blockquote>", 20);
  size_t filets = 0;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    const std::string t = row_text(l.list(), y);
    if (t.find("\xe2\x94\x80") == std::string::npos) continue;   // U+2500
    ++filets;
    // TOUT FILET COMMENCE PAR LA GOUTTIÈRE DE LA CITATION.
    CHECK_EQ(t.substr(0, 6), std::string("  \xe2\x94\x82 "));
  }
  CHECK_EQ(filets, size_t(2));   // celui sous <h1>, et le <hr>
}

// LA TABLE DES BLOCS EST TRIÉE -- SINON `std::binary_search` MENT EN SILENCE
// sur tous les noms situés après la rupture, et ceux-là redeviennent des
// éléments « en ligne » sans qu'aucun autre cas ne le voie.
TEST(web_paint_reading_mode_the_block_table_is_sorted) {
  // On l'éprouve par la SURFACE : chaque nom de la table doit être reconnu.
  static const char* kBlocs[] = {
      "address", "article", "aside", "blockquote", "body", "caption", "center",
      "col", "colgroup", "dd", "details", "dialog", "dir", "div", "dl", "dt",
      "fieldset", "figcaption", "figure", "footer", "form", "frame", "frameset",
      "h1", "h2", "h3", "h4", "h5", "h6", "header", "hgroup", "hr", "html",
      "legend", "li", "main", "menu", "nav", "noframes", "ol", "optgroup",
      "option", "p", "plaintext", "pre", "script", "section", "summary",
      "table", "tbody", "td", "tfoot", "th", "thead", "tr", "ul", "xmp"};
  for (const char* nom : kBlocs) {
    // `<X>a</X><p>b</p>` : si X est reconnu comme bloc, « a » et « b » sont
    // deux rangées séparées ; sinon « a » et « b » fusionnent en une course.
    const std::string src = std::string("<") + nom + ">a</" + nom + "><p>b</p>";
    Lu l(src, 40);
    bool a_seul = false;
    for (uint32_t y = 0; y < l.list().height(); ++y) {
      if (row_text(l.list(), y) == "ab") a_seul = true;
    }
    CHECK(!a_seul);
  }
}

// MINOR DU TOUR DE CORRECTION 1 : une liste TOTALEMENT VIDE (aucun <li>) ne
// doit ouvrir QU'UNE seule rangée vide, jamais deux -- un trou de la
// quatrième clause du brief (`is_list_container` seul, sans vérifier qu'elle
// a au moins un <li>), qui ouvrait sa propre séparatrice PUIS laissait le
// bloc suivant, la croyant être du contenu réel, ouvrir la sienne à son tour.
TEST(web_paint_reading_mode_a_fully_empty_list_opens_only_one_blank_row) {
  Lu milieu("<p>avant</p><ul></ul><p>apres</p>", 40);
  CHECK_EQ(row_text(milieu.list(), 0), std::string("avant"));
  CHECK_EQ(row_text(milieu.list(), 1), std::string(""));
  CHECK_EQ(row_text(milieu.list(), 2), std::string("apres"));
  CHECK_EQ(milieu.list().height(), uint32_t(4));

  Lu fin("<p>avant</p><ul></ul>", 40);
  CHECK_EQ(row_text(fin.list(), 0), std::string("avant"));
  CHECK_EQ(fin.list().height(), uint32_t(2));
}

// ----------------------------------------------------------------------------
// TÂCHE 9 : <script> -- LA RANGÉE « ⟨script ignoré⟩ ».
// ----------------------------------------------------------------------------
//
// ⚠️ NI `row_text()` NI UN SECOND PILOTE D'ANALYSE NE SONT REDÉFINIS ICI : la
// tâche 8 a déjà posé `row_text(const paint::DisplayList&, uint32_t)` et la
// classe `Lu` dans l'espace anonyme de CE fichier.

TEST(web_paint_reading_mode_says_a_script_was_ignored_instead_of_hiding_it) {
  Lu l("<body><p>avant</p><script>var x = 1;</script><p>apres</p></body>", 60);

  bool vue = false;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    if (row_text(l.list(), y).find("script ignor") == std::string::npos) continue;
    vue = true;
    CHECK_EQ(row_text(l.list(), y),
             std::string("⟨script ignoré : aucun moteur JavaScript avant le jalon 3⟩"));
    REQUIRE(!l.list().row(y).segments.empty());
    // attr::Dim, ET LE NŒUD DU <script> : la rangée est cliquable comme
    // n'importe quelle autre, et le hit-test y répond l'élément réel.
    CHECK_EQ(l.list().row(y).segments.front().style.attrs, uint16_t(sshos::attr::Dim));
    CHECK(l.list().row(y).segments.front().node.valid());
    CHECK_EQ(std::string(l.doc().local_name(l.list().row(y).segments.front().node)
                             .value_or("?")),
             std::string("script"));
    // ⚠️ ET LA RANGÉE N'EST PAS SÉLECTIONNABLE : ce texte n'est pas dans le
    // document. Sans kNoSource, source_at() rendrait le décalage du `<` de la
    // balise et la sélection du J4 copierait « ⟨script ignoré… » à la place
    // des octets que l'utilisateur a désignés.
    CHECK(l.list().source_at(0, y) == std::nullopt);
  }
  CHECK(vue);
}

TEST(web_paint_reading_mode_never_paints_the_body_of_a_script) {
  Lu l("<body><script>alert('ATTAQUE')</script></body>", 60);
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    CHECK(row_text(l.list(), y).find("ATTAQUE") == std::string::npos);
    CHECK(row_text(l.list(), y).find("alert") == std::string::npos);
  }
}

TEST(web_paint_reading_mode_folds_the_ignored_script_row_instead_of_losing_it) {
  // LE MODE LECTURE NE PERD JAMAIS DE CONTENU (§10.3) : à 20 colonnes la
  // déclaration tient sur plusieurs rangées, et leur concaténation la rend
  // EN ENTIER. Une troncature à `cols` passerait le cas précédent (60
  // colonnes suffisent) et échouerait ici.
  Lu l("<body><script>x</script></body>", 20);
  std::string tout;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    const std::string r = row_text(l.list(), y);
    if (r.empty()) continue;
    if (!tout.empty()) tout += " ";
    tout += r;
  }
  CHECK(tout.find("aucun moteur JavaScript avant le jalon 3⟩") != std::string::npos);
}

TEST(web_paint_reading_mode_ignores_a_script_that_lives_in_the_head) {
  // rebuild() PART DE doc.body() : un <script> du head n'est jamais
  // visité, donc jamais déclaré. Dit par un cas plutôt que déduit du
  // point de départ, qui peut changer.
  Lu l("<head><script>x</script></head><body><p>texte</p></body>", 60);
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    CHECK(row_text(l.list(), y).find("script ignor") == std::string::npos);
  }
}

// ---------------------------------------------------------------------
// TÂCHE 12 -- LES TROIS FORMES DE <li> QUI PERDAIENT LEUR PUCE.
//
// La délégation de contexte de context_of() (tour de correction 1 de la
// tâche 8) ne se déclenchait QUE pour un propriétaire de COURSE : un nœud
// Texte ou un élément EN LIGNE. Un `<li>` dont le premier enfant filtré est
// un BLOC (`<pre>`, un titre, une sous-liste) est mixte -- son entrée propre
// ne produit donc rien (case (b) de build_block()) -- et aucun de ses
// enfants n'était éligible à la délégation : le marqueur disparaissait
// SILENCIEUSEMENT. Le critère de fin écrit du jalon est « un .html local se
// lit : titres, paragraphes, LISTES » : une liste sans puce est un échec de
// ce critère, pas un point de style.
// ---------------------------------------------------------------------

TEST(web_paint_reading_mode_a_list_item_holding_only_a_pre_keeps_its_bullet) {
  Lu l("<ul><li><pre>code</pre></li><li>b</li></ul>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("\xe2\x80\xa2 code"));
  CHECK_EQ(row_text(l.list(), 1), std::string("\xe2\x80\xa2 b"));
}

TEST(web_paint_reading_mode_a_list_item_holding_only_a_heading_keeps_its_bullet) {
  // Le titre garde SON gras (le contexte délégué est celui du <li>, auquel
  // le titre ajoute le sien) -- la puce ne coûte pas l'emphase.
  Lu l("<ul><li><h1>titre</h1></li></ul>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("\xe2\x80\xa2 titre"));
  CHECK((attrs_at(l.list(), 0, 2) & sshos::attr::Bold) != 0);
}

TEST(web_paint_reading_mode_an_outer_list_item_without_bare_text_keeps_its_bullet) {
  // LA MÊME FIXTURE QUE web_paint_reading_mode_a_nested_list_indents_by_two_more,
  // MOINS LE « a » : c'est ce texte nu, et lui seul, qui déclenchait la
  // délégation. Sans lui, le <li> extérieur perdait sa puce.
  Lu l("<ul><li><ul><li>b</li></ul></li><li>c</li></ul>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("\xe2\x80\xa2"));
  CHECK_EQ(row_text(l.list(), 1), std::string("  \xe2\x80\xa2 b"));
  CHECK_EQ(row_text(l.list(), 2), std::string("\xe2\x80\xa2 c"));
}
