#include "web/engine/html_page.hpp"

#include <memory>
#include <string>
#include <vector>

#include "common/utf8.hpp"
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/engine/make_page.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// Le texte d'une rangée de la grille, plages développées -- codepoints EXACTS,
// comme tests/test_web_page.cpp. Recopié plutôt que partagé : un helper commun
// ferait tomber deux fichiers pour un seul défaut.
std::string row_text(const Grid& g, uint16_t y) {
  std::string out;
  for (const WireRow& row : g.rows_data) {
    if (row.y != y) continue;
    for (const WireRun& run : row.runs) {
      for (uint16_t k = 0; k < run.count; ++k) out += encode_utf8(run.ch);
    }
  }
  return out;
}

std::string trim_trailing_spaces(std::string s) {
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}

uint16_t attrs_at(const Grid& g, uint16_t y, uint16_t x) {
  uint16_t col = 0;
  for (const WireRow& row : g.rows_data) {
    if (row.y != y) continue;
    for (const WireRun& run : row.runs) {
      for (uint16_t k = 0; k < run.count; ++k) {
        if (col == x) return run.attrs;
        ++col;
      }
    }
  }
  return 0;
}

}  // namespace

TEST(web_engine_html_page_paints_its_paragraphs) {
  HtmlPage page("<!DOCTYPE html>\n<html><head><title>T</title></head>"
                "<body><p>Premier paragraphe</p><p>Second</p></body></html>",
                "", Url{});
  Interrupt in;
  CHECK(page.layout(30, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(4));

  Grid g;
  page.paint(g, 0, 4);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("Premier paragraphe"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 1)), std::string(""));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 2)), std::string("Second"));

  // LA RANGÉE EST TOUJOURS PLEINE, y compris au-delà de la fin du document --
  // même discipline que PlainTextPage::paint() : une rangée courte laisserait
  // le démon deviner ce qu'il y a derrière.
  CHECK_EQ(row_text(g, 3).size(), size_t(30));
  CHECK_EQ(row_text(g, 0).size(), size_t(30));
  CHECK_EQ(attrs_at(g, 0, 0), uint16_t(0));   // aucun style au J2 : la tâche 8 les pose

  // ET L'ARBRE PLUTÔT QUE L'ÉCRAN. ⚠️ CETTE LIGNE EST UN AJOUT AU CORPS DE LA
  // TÂCHE 2, ET ELLE FERME UN DÉFAUT SIGNATURE DE CE DÉPÔT :
  // `document_for_tests()` était livrée avec ZÉRO appelant, ni de production
  // ni de TEST -- exactement l'API `_for_tests` que plus personne n'appelle
  // et que le second passage de balayage.py existe pour signaler.
  CHECK_EQ(std::string(page.document_for_tests().title()), std::string("T"));

  // ET AU-DELÀ DE LA FIN DU DOCUMENT : des rangées PLEINES de blancs, jamais
  // un plantage ni une rangée courte. C'est DisplayList::row() qui le porte,
  // en rendant une RowLine vide hors bornes.
  Grid trop;
  page.paint(trop, 0, 6);
  CHECK_EQ(trim_trailing_spaces(row_text(trop, 5)), std::string(""));
  CHECK_EQ(row_text(trop, 5).size(), size_t(30));

  // ⚠️ ET REPEINDRE DANS LA MÊME GRILLE NE L'EMPILE PAS (constat I3 de la
  // revue : `out.rows_data.clear()` n'était discriminée par aucun cas). Le
  // moteur réutilise la grille d'un onglet d'une trame à l'autre ; sans le
  // vidage elle doublerait à chaque passe, et le décodeur du démon recevrait
  // deux rangées pour chaque `y`.
  page.paint(trop, 0, 6);
  CHECK_EQ(trop.rows_data.size(), size_t(6));
}

TEST(web_engine_html_page_carries_its_base_url_into_the_document) {
  // ⚠️ CE CAS DONNE À `Document::base_url()` SON UNIQUE APPELANT (constat I4 de
  // la revue). Il n'est pas là pour faire nombre : il fige LE CHEMIN COMPLET de
  // la base, qui est de la plomberie de PRODUCTION VIVANTE --
  // `RendererCore::apply_response()` prend `st.current_url`, la passe à
  // `make_page()`, qui la passe à `HtmlPage`, qui la déplace dans `Document`.
  // C'est ce qui distingue `base_url()` du groupe doctype, coupé lui : ici le
  // champ EST écrit par la production, seul son LECTEUR manque, et il arrive
  // avec la résolution d'un `a[href]` cliqué, TÂCHE 11.
  const std::optional<Url> base = parse_url("file:///var/tmp/j2/dossier/page.html");
  REQUIRE(base.has_value());
  HtmlPage page("<p>x</p>", "", *base);
  CHECK_EQ(page.document_for_tests().base_url().serialize(), base->serialize());
  CHECK_EQ(page.document_for_tests().base_url().path,
           std::string("/var/tmp/j2/dossier/page.html"));
}

TEST(web_engine_html_page_gives_no_cell_to_a_zero_width_mark) {
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2. « e » suivi de U+0301 (accent aigu
  // combinant) : DEUX points de code, UNE colonne. `col_source` n'a AUCUNE
  // entrée pour un glyphe de largeur 0, donc la peinture ne doit lui donner
  // AUCUNE cellule -- sinon la grille du fil compte une colonne de plus que
  // col_source, et source_at() cesse d'être la réciproque exacte de paint().
  // render/cell.hpp ne représente pas les graphèmes composés (§9 du maître).
  HtmlPage page(std::string("<p>e\xCC\x81x</p>"), "", Url{});
  Interrupt in;
  CHECK(page.layout(10, in) == Halt::Done);
  Grid g;
  page.paint(g, 0, 1);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("ex"));
}

TEST(web_engine_html_page_does_not_relayout_when_only_the_scroll_moves) {
  std::string html = "<body>";
  for (int i = 0; i < 40; ++i) html += "<p>ligne " + std::to_string(i) + "</p>";
  html += "</body>";
  HtmlPage page(html, "", Url{});
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  const uint32_t h = page.height();
  Grid a;
  page.paint(a, 0, 5);
  Grid b;
  page.paint(b, 10, 5);
  CHECK_EQ(page.height(), h);   // peindre ne remet JAMAIS en page
  CHECK(row_text(a, 0) != row_text(b, 0));
}

TEST(web_engine_html_page_feeds_the_parser_by_slices_and_still_gets_it_right) {
  // ⚠️ LE DOCUMENT DÉPASSE kFeedSlice, DONC LA REPRISE AU MILIEU D'UN JETON EST
  // EXERCÉE EN PRODUCTION, SUR CE CAS. C'est la mitigation de l'orpheline n° 9
  // du §15.1 : la frontière `NeedInput` n'attend pas le réseau du J5a pour
  // être traversée, elle l'est à chaque page.
  std::string html = "<p>";
  for (int i = 0; i < 200; ++i) html += "abcdefgh ";   // > 512 octets, et de loin
  html += "</p><p>apres</p>";
  CHECK(html.size() > HtmlPage::kFeedSlice * 2);

  HtmlPage page(html, "", Url{});
  Interrupt in;
  CHECK(page.layout(80, in) == Halt::Done);
  Grid g;
  page.paint(g, 0, 3);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)).substr(0, 17), std::string("abcdefgh abcdefgh"));

  // ET LE DERNIER BLOC EXISTE : un document tronqué à la dernière tranche
  // serait le mode d'échec le plus discret de toute la boucle.
  const std::string tout = page.text_in_range(SourcePos{0}, SourcePos{html.size()});
  CHECK(tout.find("apres") != std::string::npos);
}

TEST(web_engine_html_page_resumes_a_layout_that_was_stopped) {
  std::string html = "<p>";
  for (int i = 0; i < 300; ++i) html += "mot ";
  html += "</p>";
  HtmlPage page(html, "", Url{});
  int vues = 0;
  Interrupt in([&] { return ++vues == 1; });
  CHECK(page.layout(20, in) == Halt::Stopped);

  // ⚠️ C'EST CETTE VALEUR DE RETOUR, ET ELLE SEULE, QUI FAIT QUE LE MOTEUR
  // REVIENT : `st.needs_layout = (h != Halt::Done)` (renderer.cpp, tâche 1).
  // Sans elle, le document restait à moitié replié POUR TOUJOURS.
  in.reset();
  const Halt h = page.layout(20, in);
  // La seconde passe va au bout, ou s'arrête encore une fois si la source
  // réarme -- ici elle ne réarme pas, donc Done.
  CHECK(h == Halt::Done);
  CHECK(page.height() > 1);

  HtmlPage temoin(html, "", Url{});
  Interrupt libre;
  CHECK(temoin.layout(20, libre) == Halt::Done);
  CHECK_EQ(page.height(), temoin.height());
}

TEST(web_engine_html_page_source_at_survives_a_resize) {
  // LE FRÈRE EXACT de web_page_source_at_survives_a_resize (J1) : sans lui, la
  // couverture du J1 aurait RÉGRESSÉ au moment même où PlainTextPage cesse
  // d'être le seul type de page.
  HtmlPage page("<p>alpha beta gamma delta</p>", "", Url{});
  Interrupt in;
  CHECK(page.layout(11, in) == Halt::Done);
  const std::optional<SourcePos> etroit = page.source_at(0, 1, 0);
  REQUIRE(etroit.has_value());
  CHECK(page.layout(40, in) == Halt::Done);
  const std::optional<SourcePos> large = page.source_at(0, 0, 0);
  REQUIRE(large.has_value());
  CHECK_EQ(large->offset, size_t(3));
  CHECK(etroit->offset > large->offset);
}

TEST(web_engine_html_page_flushes_a_truncated_utf8_tail_into_the_document) {
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2, ET LE CORPS LE PRÉVOYAIT : « retirer
  // `parser_.append(dec_.finish());` fait tomber
  // ..._feeds_the_parser_by_slices... sur un document se terminant par un
  // caractère accentué (l'ajouter à la fixture si le retrait ne mord pas) ».
  // Il ne mordait pas, et il ne POUVAIT pas : `pending_` n'est non vide en fin
  // de source que si la SOURCE ELLE-MÊME se termine au milieu d'une séquence
  // -- une frontière de tranche, elle, est toujours recollée par la tranche
  // suivante. C'est donc un document TRONQUÉ qu'il faut, pas un document
  // accentué : une page coupée par un réseau qui lâche.
  //
  // Sans le vidage, le 0xC3 final reste retenu pour toujours et le dernier
  // caractère de la page DISPARAÎT en silence.
  HtmlPage page(std::string("<p>fin\xC3"), "", Url{});
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  Grid g;
  page.paint(g, 0, 1);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("fin\xEF\xBF\xBD"));
}

TEST(web_engine_html_page_never_paints_wider_than_the_viewport) {
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2. Le mode lecture NE PERD JAMAIS DE
  // CONTENU : un glyphe plus large que la rangée y passe QUAND MÊME (`if (fin
  // == i) ++fin;`). C'est donc la peinture, et elle seule, qui doit refuser de
  // déborder -- sans `if (x + w > cols_) break;`, la rangée du fil porterait
  // DEUX colonnes sur une grille d'UNE, et c'est le démon qui hériterait de
  // l'incohérence. Aucune fixture de la tâche ne peignait un glyphe pleine
  // chasse à une largeur qui ne le contient pas.
  HtmlPage page("<p>日x</p>", "", Url{});
  Interrupt in;
  CHECK(page.layout(1, in) == Halt::Done);
  Grid g;
  page.paint(g, 0, 2);
  CHECK_EQ(row_text(g, 0), std::string(" "));   // le 日 ne tient pas : omis, pas débordé
  CHECK_EQ(row_text(g, 1), std::string("x"));
}

namespace {

Response reponse(const std::string& mime, const std::string& corps) {
  Response r;
  r.id = 1;
  r.ok = true;
  r.mime = mime;
  r.body = corps;
  return r;
}

// Le premier caractère peint : c'est le SEUL oracle qui distingue vraiment les
// deux types de page, parce qu'un HtmlPage sur du HTML ne peint pas les
// balises et qu'un PlainTextPage les peint TOUTES.
std::string premiere_rangee(Page& p, uint16_t cols) {
  Interrupt in;
  CHECK(p.layout(cols, in) == Halt::Done);
  Grid g;
  p.paint(g, 0, 1);
  return trim_trailing_spaces(row_text(g, 0));
}

}  // namespace

TEST(web_engine_make_page_reads_the_mime_type) {
  // ⚠️ AVANT CETTE TÂCHE, `resp.mime` N'AVAIT AUCUN LECTEUR DANS TOUT LE DÉPÔT
  // -- écrit à loader.cpp:229 et :264, lu nulle part. C'est ce cas-ci, et le
  // suivant, qui le lui donnent.
  const Url base;
  const std::string corps = "<p>bonjour</p>";
  std::unique_ptr<Page> html = make_page(reponse("text/html", corps), base);
  REQUIRE(html != nullptr);
  CHECK_EQ(premiere_rangee(*html, 40), std::string("bonjour"));

  std::unique_ptr<Page> texte = make_page(reponse("text/plain", corps), base);
  REQUIRE(texte != nullptr);
  CHECK_EQ(premiere_rangee(*texte, 40), std::string("<p>bonjour</p>"));

  // TOUT LE RESTE EST DU TEXTE BRUT, comme au J1 -- jamais une page vide,
  // jamais un refus.
  std::unique_ptr<Page> inconnu = make_page(reponse("application/x-truc", corps), base);
  REQUIRE(inconnu != nullptr);
  CHECK_EQ(premiere_rangee(*inconnu, 40), std::string("<p>bonjour</p>"));
}

TEST(web_engine_make_page_ignores_the_mime_parameters_and_the_case) {
  // ⚠️ load_data_url() MET TOUT L'EN-TÊTE DANS `mime` (loader.cpp:264), donc
  // `data:text/html;charset=utf-8,...` arrive comme « text/html;charset=utf-8 ».
  // Comparer la chaîne entière ferait qu'une data: url en HTML s'afficherait
  // en TEXTE BRUT -- et c'est exactement la forme que les cas de
  // test_web_renderer.cpp emploient le plus.
  const Url base;
  const std::string corps = "<p>ici</p>";
  for (const char* type : {"text/html;charset=utf-8", "TEXT/HTML", " text/html ",
                           "Text/Html; charset=UTF-8"}) {
    std::unique_ptr<Page> p = make_page(reponse(type, corps), base);
    REQUIRE(p != nullptr);
    CHECK_EQ(premiere_rangee(*p, 40), std::string("ici"));
  }
}

TEST(web_engine_make_page_keeps_the_named_error_page) {
  // LA BRANCHE D'ERREUR DU J1, INCHANGÉE AU CARACTÈRE PRÈS : `resp.error` EST
  // peinte, jamais avalée -- une page qui échoue DOIT dire pourquoi. Elle vit
  // ICI plutôt que chez l'appelant parce que make_page() est LE point de
  // branchement, et le seul : deux endroits qui décident quelle page
  // construire, c'est le second qu'on oublie de brancher.
  Response r;
  r.id = 2;
  r.ok = false;
  r.mime = "text/html";
  r.error = "fichier introuvable";
  std::unique_ptr<Page> p = make_page(r, Url{});
  REQUIRE(p != nullptr);
  CHECK_EQ(premiere_rangee(*p, 40), std::string("Erreur : fichier introuvable"));
}

TEST(web_engine_make_page_hands_the_transport_charset_to_the_page) {
  // ⚠️ SANS LA LIGNE `HtmlPage(resp.body, resp.charset, base)` DE
  // make_page.cpp, CE CAS EST LE SEUL QUI TOMBE, et il tombe sur du mojibake
  // plutôt que sur une valeur de retour : `data:` porte son charset dans le
  // paramètre que load_data_url() vient de déplacer, et une page latin-1 lue
  // en UTF-8 rend U+FFFD sur CHAQUE accent.
  Response r;
  r.id = 3;
  r.ok = true;
  r.mime = "text/html";
  r.charset = "windows-1252";
  r.body = "<p>caf\xE9</p>";
  std::unique_ptr<Page> p = make_page(r, Url{});
  REQUIRE(p != nullptr);
  CHECK_EQ(premiere_rangee(*p, 40), std::string("café"));

  // ET L'ÉTIQUETTE VIDE RETOMBE SUR LE DÉFAUT DÉCLARÉ, UTF-8 (§6).
  r.charset.clear();
  r.body = "<p>caf\xC3\xA9</p>";
  std::unique_ptr<Page> q = make_page(r, Url{});
  REQUIRE(q != nullptr);
  CHECK_EQ(premiere_rangee(*q, 40), std::string("café"));
}
