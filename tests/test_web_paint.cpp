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
