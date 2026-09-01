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
    while (parser.pump(libre) != html::ParseStatus::Done) {
    }
  }
};

// Le texte d'une rangée de la liste, segments concaténés.
std::string row_text(const DisplayList& l, uint32_t y) {
  std::string out;
  for (const Segment& s : l.row(y).segments) out += s.text;
  return out;
}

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
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(1));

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
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(2));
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

TEST(web_paint_reading_mode_paints_nothing_for_a_style_or_script_inside_the_body) {
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2, ET IL FERME UN TROU MESURÉ. Le corps
  // annonçait que `..._ignores_the_head_and_paints_only_the_body` discriminait
  // la liste `style`/`title`/`script` de gather(). Il ne le fait PAS :
  // rebuild() ne parcourt que les enfants de <body>, donc le <head> et son
  // <title> ne sont JAMAIS visités -- ce cas-là tient par la RACINE du
  // parcours, pas par la liste de noms. La liste ne sert que lorsque l'un des
  // trois est DANS le corps, ce qui est le cas ordinaire d'une vraie page :
  // sans elle, la feuille de style s'imprime comme un paragraphe.
  Analysee p("<body><p>avant</p><style>x{}</style><script>var a=1;</script>"
             "<title>T</title><p>apres</p></body>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("avant"));
  CHECK_EQ(row_text(l, 2), std::string("apres"));
  CHECK_EQ(l.height(), uint32_t(4));
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(2));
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

TEST(web_paint_text_in_range_skips_the_tags) {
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

  // ET LE NŒUD, pour le clic de la tâche 11 : c'est le <p>, pas le Document.
  CHECK(l.node_at(0, 0) == *p.doc.first_child(p.doc.body()));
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
  // LE COMMENTAIRE N'A PRODUIT AUCUN BLOC : deux blocs, quatre rangées.
  CHECK_EQ(l.height(), uint32_t(4));
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(2));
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

  // UNE mutation, UN bloc rebâti -- pas trois.
  {
    dom::Mutation mut(t.doc);
    CHECK(mut.set_attr(t.p2, "id", "cible"));
  }
  CHECK(b.rebuild(t.doc, 20, none, l) == Halt::Done);
  CHECK_EQ(l.blocks_rebuilt_for_tests(), apres_un + 1u);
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
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(1));

  paint::ReadingModeBuilder plein;
  paint::DisplayList complete;
  Interrupt libre;
  CHECK(plein.rebuild(doc, 30, libre, complete) == Halt::Done);
  REQUIRE_EQ(l.height(), complete.height());
  for (uint32_t y = 0; y < l.height(); ++y) CHECK_EQ(row_text(l, y), row_text(complete, y));
}
