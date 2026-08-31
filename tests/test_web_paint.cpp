#include "web/paint/reading_mode.hpp"

#include <string>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/parser.hpp"
#include "web/paint/display_list.hpp"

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
  // ⚠️ CONSTAT C2 DE LA REVUE. `gather()` était RÉCURSIVE, d'un niveau de pile
  // par niveau d'imbrication, sans aucune borne. Rien en amont ne borne la
  // profondeur : `Loader::kMaxFileBytes` vaut 8 Mio et `Document::kMaxNodes`
  // vaut 2²⁰. MESURÉ, `ulimit -s` = 8192 : 45 000 niveaux -- 135 018 octets,
  // soit 1,6 % du plafond que le chargeur accepte -- tuaient le processus par
  // SIGSEGV. Ce cas ne rougit donc pas sur une assertion : le processus ouvrier
  // DISPARAÎT, et le harnais le rapporte comme « processus ouvrier interrompu ».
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
  std::string html = "<html><body>";
  for (int i = 0; i < 60000; ++i) html += "<b>";
  html += "coucou";
  Analysee p(html);
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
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
