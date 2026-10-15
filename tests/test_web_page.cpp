#include "web/engine/page.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/utf8.hpp"
#include "harness.hpp"
#include "render/width.hpp"
#include "web/engine/halt.hpp"
#include "web/engine/html_page.hpp"
#include "web/engine/interrupt.hpp"
#include "web/text/sniff.hpp"
#include "web/url/url.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// Le texte d'une rangée de la grille, plages développées -- codepoints
// EXACTS (pas de troncature ASCII) : indispensable pour vérifier un glyphe
// pleine chasse ou un caractère de remplacement.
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

// Les codepoints bruts d'une rangée, comptes développés -- pour inspecter
// exactement ce qui a atteint la grille, sans repasser par un décodage
// UTF-8 qui masquerait un octet de contrôle égaré.
std::vector<char32_t> row_codepoints(const Grid& g, uint16_t y) {
  std::vector<char32_t> out;
  for (const WireRow& row : g.rows_data) {
    if (row.y != y) continue;
    for (const WireRun& run : row.runs) {
      for (uint16_t k = 0; k < run.count; ++k) out.push_back(run.ch);
    }
  }
  return out;
}

// Ôte les espaces de fin -- la rangée peinte est TOUJOURS pleine (padding),
// et la plupart des cas ici ne s'intéressent qu'au contenu.
std::string trim_trailing_spaces(std::string s) {
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}

Grid paint_grid(const Page& p, uint32_t scroll, uint16_t rows) {
  Grid g;
  p.paint(g, scroll, rows);
  return g;
}

// Une base file: pour les cas HtmlPage. Écrite à la main plutôt que par
// parse_url() : ce fichier teste la page, pas l'analyseur d'URL.
Url base_fichier(std::string chemin) {
  Url u;
  u.scheme = "file";
  u.has_host = true;
  u.path = std::move(chemin);
  return u;
}

// La position (x, y) de la première cellule d'un mot dans la page peinte.
bool cellule_du_mot(const HtmlPage& p, uint16_t cols, uint16_t rows,
                    std::string_view mot, uint16_t& x, uint16_t& y) {
  Grid g;
  g.cols = cols;
  g.rows = rows;
  p.paint(g, 0, rows);
  for (uint16_t ligne = 0; ligne < rows; ++ligne) {
    const std::string t = row_text(g, ligne);
    const size_t i = t.find(mot);
    if (i == std::string::npos) continue;
    x = static_cast<uint16_t>(i);
    y = ligne;
    return true;
  }
  return false;
}

}  // namespace

TEST(web_page_wraps_at_the_viewport_width) {
  PlainTextPage page("the quick brown fox jumps over the lazy dog");
  Interrupt in;

  CHECK(page.layout(10, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(5));
  Grid g10 = paint_grid(page, 0, 5);
  CHECK_EQ(trim_trailing_spaces(row_text(g10, 0)), std::string("the quick"));
  CHECK_EQ(trim_trailing_spaces(row_text(g10, 1)), std::string("brown fox"));
  CHECK_EQ(trim_trailing_spaces(row_text(g10, 2)), std::string("jumps over"));
  CHECK_EQ(trim_trailing_spaces(row_text(g10, 3)), std::string("the lazy"));
  CHECK_EQ(trim_trailing_spaces(row_text(g10, 4)), std::string("dog"));

  // REPLIÉ AUTREMENT à une autre largeur -- ce n'est pas la même mise en
  // page qu'on relit, c'en est une nouvelle.
  CHECK(page.layout(20, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(3));
  Grid g20 = paint_grid(page, 0, 3);
  CHECK_EQ(trim_trailing_spaces(row_text(g20, 0)), std::string("the quick brown fox"));
  CHECK_EQ(trim_trailing_spaces(row_text(g20, 1)), std::string("jumps over the lazy"));
  CHECK_EQ(trim_trailing_spaces(row_text(g20, 2)), std::string("dog"));
}

TEST(web_page_breaks_on_a_space_rather_than_mid_word) {
  // cols=7 : un repli NAÏF caractère par caractère mettrait "abcde f" sur la
  // première rangée (7 cellules exactement) et casserait "fg" en "f" / "g".
  // Le repli qui respecte les mots laisse "fg" ENTIER sur la rangée
  // suivante, et l'espace de coupure disparaît plutôt que de finir la
  // rangée.
  PlainTextPage page("abcde fg");
  Interrupt in;
  CHECK(page.layout(7, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(2));

  Grid g = paint_grid(page, 0, 2);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("abcde"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 1)), std::string("fg"));
}

TEST(web_page_breaks_mid_word_when_a_word_is_wider_than_the_viewport) {
  // Un seul "mot" de 10 caractères, aucune espace : le cas dégénéré. Coupé
  // en rangées de 4, AUCUN caractère ne doit disparaître.
  PlainTextPage page("abcdefghij");
  Interrupt in;
  CHECK(page.layout(4, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(3));

  Grid g = paint_grid(page, 0, 3);
  const std::string r0 = trim_trailing_spaces(row_text(g, 0));
  const std::string r1 = trim_trailing_spaces(row_text(g, 1));
  const std::string r2 = trim_trailing_spaces(row_text(g, 2));
  CHECK_EQ(r0, std::string("abcd"));
  CHECK_EQ(r1, std::string("efgh"));
  CHECK_EQ(r2, std::string("ij"));
  CHECK_EQ(r0 + r1 + r2, std::string("abcdefghij"));
}

TEST(web_page_counts_a_wide_glyph_as_two_columns) {
  // Deux sinogrammes, chacun compté 2 colonnes par char_width() -- jamais
  // size() (qui compterait des OCTETS UTF-8, sans rapport avec la largeur
  // affichée).
  const std::string kanji = "\xe4\xb8\xad\xe6\x96\x87";  // "中文"
  PlainTextPage wide(kanji);
  Interrupt in;

  // 4 colonnes : les deux tiennent sur UNE rangée (2 + 2 == 4).
  CHECK(wide.layout(4, in) == Halt::Done);
  CHECK_EQ(wide.height(), uint32_t(1));
  Grid g4 = paint_grid(wide, 0, 1);
  const auto cps4 = row_codepoints(g4, 0);
  REQUIRE(cps4.size() >= 2);
  CHECK_EQ(cps4[0], char32_t(0x4E2D));
  CHECK_EQ(cps4[1], char32_t(0x6587));

  // 3 colonnes : si la largeur était comptée à 1 par glyphe (comme size()
  // le suggérerait pour des caractères ASCII), les deux tiendraient encore.
  // À 2 colonnes chacun, le second déborde et passe à la rangée suivante.
  CHECK(wide.layout(3, in) == Halt::Done);
  CHECK_EQ(wide.height(), uint32_t(2));
  Grid g3 = paint_grid(wide, 0, 2);
  const auto row0 = row_codepoints(g3, 0);
  const auto row1 = row_codepoints(g3, 1);
  REQUIRE(!row0.empty());
  REQUIRE(!row1.empty());
  CHECK_EQ(row0[0], char32_t(0x4E2D));
  CHECK_EQ(row1[0], char32_t(0x6587));
}

// LE DOCUMENT QUI DÉPASSE 65 535 RANGÉES (revue finale du jalon 1, C1 de la
// tranche 2). Une ligne par rangée, étiquetée par son numéro : la rangée
// peinte se relit donc directement. 70 000 lignes de « Ln » font ~470 Kio --
// n'importe quel journal système les dépasse.
std::string tall_document(size_t lines) {
  std::string out;
  out.reserve(lines * 8);
  for (size_t i = 0; i < lines; ++i) {
    out += 'L';
    out += std::to_string(i);
    out += '\n';
  }
  return out;
}

TEST(web_page_paints_the_right_rows_past_the_sixteen_bit_boundary) {
  // LE DÉFAUT : `paint()` prenait un `uint16_t scroll` alors que
  // `Page::height()` et `TabState::scroll` sont des `uint32_t`, et
  // `compose()` (web/renderer/renderer.cpp) y versait le second sans
  // conversion explicite. Au-delà de la rangée 65 535, la vue REBOUCLAIT EN
  // HAUT DU DOCUMENT -- sans un mot, sur une grille par ailleurs valide.
  // `-Werror` ne peut pas voir ce rétrécissement-là.
  constexpr size_t kLignes = 70000;
  PlainTextPage page(tall_document(kLignes));
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  REQUIRE_EQ(page.height(), static_cast<uint32_t>(kLignes));

  // En deçà de la frontière : déjà juste avant le correctif.
  CHECK_EQ(trim_trailing_spaces(row_text(paint_grid(page, 65535u, 1), 0)),
           std::string("L65535"));

  // ⚠️ LA FRONTIÈRE EXACTE : 65 536 rendait « L0 » -- le sommet du document.
  CHECK_EQ(trim_trailing_spaces(row_text(paint_grid(page, 65536u, 1), 0)),
           std::string("L65536"));
  CHECK_EQ(trim_trailing_spaces(row_text(paint_grid(page, 65540u, 1), 0)),
           std::string("L65540"));
  // Le bas du document, là où le défilement s'arrête réellement.
  CHECK_EQ(trim_trailing_spaces(row_text(paint_grid(page, 69980u, 1), 0)),
           std::string("L69980"));
}

TEST(web_page_source_at_stays_exact_past_the_sixteen_bit_boundary) {
  // MÊME RÉTRÉCISSEMENT, MÊME FRONTIÈRE, sur la méthode dont la SÉLECTION
  // du jalon 4 sera le premier appelant : elle aurait désigné un offset
  // source situé 65 536 rangées trop haut.
  constexpr size_t kLignes = 70000;
  const std::string source = tall_document(kLignes);
  PlainTextPage page(source);
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);

  // ⚠️ LE DÉFILEMENT VIENT D'UNE VALEUR CALCULÉE À L'EXÉCUTION, jamais d'un
  // littéral -- c'est la forme de la production (`compose()` verse
  // `st.scroll`), et c'est exactement ce qui rendait le défaut invisible :
  // un littéral 65536 rétréci en uint16_t déclencherait `-Woverflow`, un
  // uint32_t d'exécution ne déclenche rien du tout.
  const uint32_t scroll = page.height() - 4464;   // = 65 536
  REQUIRE_EQ(scroll, 65536u);
  const auto pos = page.source_at(0, 0, scroll);
  REQUIRE(pos.has_value());
  // L'offset désigné doit tomber sur le « L » de « L65536 », pas sur celui
  // de « L0 ».
  CHECK_EQ(source.compare(pos->offset, 7, "L65536\n"), 0);
  CHECK(pos->offset > 0);
}

TEST(web_page_scrolling_does_not_relayout) {
  // LA PROPRIÉTÉ QUI DÉCIDE DE TOUT : repeindre à un défilement différent ne
  // doit JAMAIS relancer layout(). Le compteur est le seul juge -- un texte
  // assez long pour ne pas tenir dans une seule rangée, pour que le
  // défilement ait un sens.
  std::string source;
  for (int i = 0; i < 200; ++i) source += "rangee " + std::to_string(i) + "\n";
  PlainTextPage page(source);
  Interrupt in;

  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.layout_count_for_tests(), uint32_t(1));
  const uint32_t total = page.height();
  REQUIRE(total > 100);

  for (int i = 0; i < 100; ++i) {
    Grid g;
    page.paint(g, static_cast<uint16_t>(i % (total - 10)), 10);
  }

  CHECK_EQ(page.layout_count_for_tests(), uint32_t(1));
}

TEST(web_page_paints_nothing_above_the_scroll_origin) {
  std::string source;
  for (int i = 0; i < 10; ++i) source += "ligne" + std::to_string(i) + "\n";
  PlainTextPage page(source);
  Interrupt in;
  CHECK(page.layout(10, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(10));

  Grid g = paint_grid(page, 3, 4);
  CHECK_EQ(g.rows_data.size(), size_t(4));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("ligne3"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 1)), std::string("ligne4"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 2)), std::string("ligne5"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 3)), std::string("ligne6"));

  // RIEN au-dessus de l'origine du défilement : ni ligne0, ni ligne1, ni
  // ligne2 ne doivent apparaître nulle part dans la fenêtre peinte.
  for (uint16_t y = 0; y < 4; ++y) {
    const std::string t = row_text(g, y);
    CHECK(t.find("ligne0") == std::string::npos);
    CHECK(t.find("ligne1") == std::string::npos);
    CHECK(t.find("ligne2") == std::string::npos);
  }
}

TEST(web_page_text_in_range_returns_the_source_not_the_grid) {
  // "the quick brown fox" à cols=10 replie ENTRE "quick" et "brown" : la
  // grille perd l'espace de coupure (row0 finit par "quick", row1 commence
  // par "brown", sans rien entre). §12 : text_in_range lit le SOURCE, donc
  // "quick brown" doit ressortir AVEC son espace -- jamais avec un retour à
  // la ligne introduit par le repli, jamais amputé de l'espace non plus.
  const std::string source = "the quick brown fox";
  PlainTextPage page(source);
  Interrupt in;
  CHECK(page.layout(10, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(2));

  Grid g = paint_grid(page, 0, 2);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("the quick"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 1)), std::string("brown fox"));

  // Concaténer la grille perd l'espace -- exactement ce que text_in_range
  // ne doit PAS faire.
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)) + trim_trailing_spaces(row_text(g, 1)),
           std::string("the quickbrown fox"));

  const std::string extrait = page.text_in_range(SourcePos{4}, SourcePos{15});
  CHECK_EQ(extrait, std::string("quick brown"));
  CHECK_EQ(source.substr(4, 15 - 4), extrait);
}

TEST(web_page_source_at_survives_a_resize) {
  // "hello world" à cols=5 : "hello" puis "world" sur deux rangées. La
  // position source du 'w' de "world" (rangée 1, colonne 0) doit encore
  // désigner "world" après un redimensionnement qui fait tenir tout le
  // texte sur UNE seule rangée -- la sélection posée avant ne doit pas
  // bouger avec la géométrie.
  PlainTextPage page("hello world");
  Interrupt in;
  CHECK(page.layout(5, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(2));

  const auto pos = page.source_at(0, 1, 0);
  REQUIRE(pos.has_value());
  CHECK_EQ(pos->offset, size_t(6));

  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(1));  // tient maintenant sur une seule rangée

  const std::string toujours = page.text_in_range(*pos, SourcePos{pos->offset + 5});
  CHECK_EQ(toujours, std::string("world"));
}

TEST(web_page_layout_stops_when_interrupted) {
  std::string source;
  for (int i = 0; i < 50; ++i) source += "l" + std::to_string(i) + "\n";

  // SANS arrêt demandé : les 50 lignes sont toutes traitées.
  {
    PlainTextPage page(source);
    Interrupt in;
    CHECK(page.layout(20, in) == Halt::Done);
    CHECK_EQ(page.height(), uint32_t(50));
  }

  // ARRÊT DÉJÀ ARMÉ avant le premier appel : layout() doit s'arrêter tout de
  // suite, jamais après avoir tout traité (ce serait ignorer Interrupt).
  // Une rangée est tout de même produite -- la garantie « au moins une
  // rangée par ligne logique » vaut aussi pour une ligne abandonnée -- mais
  // elle est VIDE, et c'est voulu : depuis le ruling T7-R3 la granularité de
  // l'interruption est celle du GLYPHE, donc un arrêt déjà armé n'en laisse
  // replier aucun. (Ce commentaire disait « interruptible dès la première
  // ligne » au sens de la GRANULARITÉ ; c'était la lecture d'un commentaire
  // de plan corrompu, corrigé depuis.) C'est le changement d'une ligne --
  // l'appel à stopped() -- que ce cas met en évidence : la couture de la
  // tâche 6 a désormais un appelant réel.
  {
    PlainTextPage page(source);
    Interrupt in;
    in.request_stop();
    CHECK(page.layout(20, in) == Halt::Stopped);
    CHECK_EQ(page.height(), uint32_t(1));
  }
}

TEST(web_page_handles_crlf_and_a_missing_final_newline) {
  // CRLF entre les lignes, ET AUCUN retour à la ligne final -- les deux
  // formes de fichier réel dans le même texte.
  PlainTextPage page("line1\r\nline2\r\nline3");
  Interrupt in;
  CHECK(page.layout(20, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(3));

  Grid g = paint_grid(page, 0, 3);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("line1"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 1)), std::string("line2"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 2)), std::string("line3"));

  // Aucun \r n'a dû fuiter dans la grille.
  for (uint16_t y = 0; y < 3; ++y) {
    for (char32_t cp : row_codepoints(g, y)) CHECK(cp != char32_t('\r'));
  }
}

TEST(web_page_replaces_control_characters_it_cannot_render) {
  // Un ESC (\033) ET un DEL (0x7F), au milieu d'un texte par ailleurs banal.
  // Ni l'un ni l'autre ne doit jamais atteindre la grille tel quel : sur un
  // vrai terminal, un \033 relayé déplacerait le curseur.
  std::string source = "AB";
  source += '\033';
  source += "C";
  source += static_cast<char>(0x7F);
  source += "D";
  PlainTextPage page(source);
  Interrupt in;
  CHECK(page.layout(20, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(1));

  Grid g = paint_grid(page, 0, 1);
  const auto cps = row_codepoints(g, 0);
  REQUIRE(cps.size() >= 6);

  // REMPLACÉS, pas perdus : les six positions restent occupées --
  // A, B, <ESC substitué>, C, <DEL substitué>, D.
  CHECK_EQ(cps[0], char32_t('A'));
  CHECK_EQ(cps[1], char32_t('B'));
  CHECK_EQ(cps[3], char32_t('C'));
  CHECK_EQ(cps[5], char32_t('D'));

  for (char32_t cp : cps) {
    const bool est_controle = cp < 0x20 || (cp >= 0x7F && cp < 0xA0);
    CHECK(!est_controle);
  }
}

// --- Cas ajoutés après la campagne de mutation (tâche 7) : chaque
// survivante devient ici un cas, sauf M4 (équivalence déclarée sur place
// dans page.cpp, même argument que le RowBuilder de la tâche 3).
//
// ET LES DEUX MUTATIONS CLASSÉES « INVALIDES » ONT ÉTÉ REJOUÉES sous une
// forme qui compile, parce qu'« invalide » veut dire verdict INCONNU et
// jamais « couverte » : une mutation que `-Werror` refuse ne dit RIEN de
// ce que la suite mord. M16_paint_ignores_scroll était bien morte (sept
// assertions) ; M9_empty_line_row_dropped, elle, SURVIVAIT -- le dernier
// cas de ce fichier est le sien. ---

TEST(web_page_replaces_the_control_character_at_the_exact_boundary) {
  // M1_control_lower_bound a survécu : `cp < 0x20` mué en `cp < 0x1F`
  // laisse passer EXACTEMENT 0x1F (US, Unit Separator) sans le substituer,
  // puisque 0x1F n'est pas STRICTEMENT inférieur à 0x1F. \033 (0x1B) et DEL
  // (0x7F), déjà couverts par l'autre cas, ne touchent pas cette frontière
  // précise -- il fallait la valeur elle-même.
  std::string source = "A";
  source += static_cast<char>(0x1F);
  source += "B";
  PlainTextPage page(source);
  Interrupt in;
  CHECK(page.layout(20, in) == Halt::Done);

  Grid g = paint_grid(page, 0, 1);
  const auto cps = row_codepoints(g, 0);
  REQUIRE(cps.size() >= 3);
  CHECK_EQ(cps[0], char32_t('A'));
  CHECK(cps[1] != char32_t(0x1F));  // remplacé, jamais relayé tel quel
  CHECK_EQ(cps[2], char32_t('B'));
}

TEST(web_page_wrap_space_exactly_filling_the_row_still_maps_to_its_source) {
  // M6_wrap_space_boundary_off_by_one a survécu : `width + 1 > cols` mué en
  // `width + 1 >= cols` droppe l'espace de coupure UN COLONNE TROP TÔT --
  // quand il tiendrait pile à la dernière colonne. row_text() ne voit rien
  // (paint() REMPLIT la rangée courte de la même façon dans les deux cas),
  // donc c'est source_at() -- qui lit col_offset, une structure posée au
  // layout et jamais retouchée par le remplissage de paint() -- qui
  // distingue : « abcde » (5) + l'espace tient PILE à la colonne 5 sur une
  // rangée de 6.
  PlainTextPage page("abcde f");
  Interrupt in;
  CHECK(page.layout(6, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(2));

  const auto pos = page.source_at(5, 0, 0);
  REQUIRE(pos.has_value());
  CHECK_EQ(pos->offset, size_t(5));  // l'espace lui-même, dans "abcde f"
}

TEST(web_page_text_in_range_clamps_an_out_of_range_position) {
  // M14_text_in_range_no_clamp a survécu : retirer le clamp de `hi` sur
  // source_.size() ne casse PAS le cas où seul `hi` déborde (std::string
  // ::substr borne déjà `count`) -- mais si `lo` (le plus petit des deux
  // offsets) déborde AUSSI, `substr(lo, ...)` avec `lo > size()` LÈVE
  // std::out_of_range. text_in_range() n'a AUCUN appelant de production
  // dans ce jalon (§ ci-dessus, page.hpp) : son seul garde-fou est ce cas.
  PlainTextPage page("ab");

  // hi seul deborde : deja sans danger via substr(), mais verifie la
  // valeur rendue.
  CHECK_EQ(page.text_in_range(SourcePos{0}, SourcePos{1000}), std::string("ab"));

  // lo ET hi debordent : sans le clamp de hi, `lo = std::min(lo, hi)` ne
  // ramène JAMAIS lo en dessous de source_.size(), et substr(50, ...) lève.
  CHECK_EQ(page.text_in_range(SourcePos{50}, SourcePos{100}), std::string());
}

TEST(web_page_paint_pads_a_short_row_to_the_full_width) {
  // M17_paint_row_not_padded a survécu : retirer la boucle de remplissage
  // ne casse aucun des onze cas nommés, parce qu'ils trim_trailing_spaces()
  // tous leurs textes avant de comparer. Ce cas compare la rangée BRUTE,
  // sans trim : « toujours pleine », comme full_row() dans renderer.cpp.
  PlainTextPage page("hi");
  Interrupt in;
  CHECK(page.layout(10, in) == Halt::Done);

  Grid g = paint_grid(page, 0, 1);
  const std::string brut = row_text(g, 0);
  CHECK_EQ(brut.size(), size_t(10));
  CHECK_EQ(brut, std::string("hi") + std::string(8, ' '));
}

TEST(web_page_paint_truncates_safely_when_a_glyphs_width_grows_after_layout) {
  // M18_wide_glyph_width_ignored_in_paint a survécu, ET C'EST CELLE QUE LA
  // BRIEF NOMME EXPLICITEMENT (char_width, jamais size()). Aucun des onze
  // cas nommés ne peut la tuer : layout() et paint() calculent TOUJOURS
  // char_width() dans le MÊME état global (`ambiguous_wide()`), donc une
  // rangée construite par layout() ne déborde jamais quand paint() la
  // relit -- le garde de paint() (`x + w > cols_`) est alors INATTEIGNABLE
  // par construction, et le rester serait une fausse équivalence : la
  // frontière EST franchissable, par le SEUL canal qui la franchit
  // réellement -- `set_ambiguous_wide()` change la largeur d'UN
  // caractère ambigu (§4.1 de la spec) SANS relayout, exactement comme un
  // client qui annoncerait sa largeur ambiguë entre deux mises en page.
  //
  // "ab°" (degré, U+00B0, largeur AMBIGUË) tient en 3 colonnes tant que
  // l'ambiguë reste étroite (1+1+1) ; layout() ne le sait qu'à CE moment.
  set_ambiguous_wide(false);
  PlainTextPage page("ab\xC2\xB0");  // 'a' 'b' '°' (U+00B0 en UTF-8)
  Interrupt in;
  CHECK(page.layout(3, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(1));

  // Le degré devient LARGE après la mise en page, sans nouveau layout() --
  // le scénario que le garde de paint() doit absorber.
  set_ambiguous_wide(true);
  Grid g = paint_grid(page, 0, 1);

  uint32_t largeur_totale = 0;
  for (const WireRow& row : g.rows_data) {
    for (const WireRun& run : row.runs) {
      largeur_totale += static_cast<uint32_t>(char_width(run.ch)) * run.count;
    }
  }
  set_ambiguous_wide(false);  // état remis à plat pour les cas suivants

  // JAMAIS plus de `cols_` colonnes déclarées, quoi qu'il arrive au
  // caractère ambigu -- une rangée qui en promettrait plus mentirait au
  // reste du pipeline (le décodeur du fil rejette déjà une rangée dont la
  // largeur dépasse `cols`, web/wire/wire.cpp).
  CHECK(largeur_totale <= 3);
}

TEST(web_page_layout_never_inserts_a_blank_row_for_a_glyph_wider_than_the_viewport) {
  // TROUVÉ EN CONSTRUISANT LE CAS CI-DESSUS (pas une survivante nommée par
  // la brief ni par la campagne, mais un défaut réel découvert au passage,
  // voir le commentaire sur `width > 0` dans wrap_line(), page.cpp) : un
  // SEUL glyphe pleine chasse dans un viewport d'UNE SEULE colonne ne peut
  // être scindé par personne -- rien ne le précède sur sa rangée. Avant
  // correction, le point de coupure caractère-par-caractère flush()ait
  // quand même une rangée `current` déjà vide, insérant une rangée FANTÔME
  // avant le glyphe lui-même.
  PlainTextPage page("\xe4\xb8\xad");  // "中", largeur 2
  Interrupt in;
  CHECK(page.layout(1, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(1));  // PAS 2 : aucune rangée fantôme
}

TEST(web_page_keeps_a_blank_line_as_its_own_row) {
  // M9_empty_line_row_dropped avait été classée INVALIDE par la campagne
  // (elle ne compilait pas sous -Werror). Rejouée sous une forme qui
  // compile -- `out.size() == rows_before` mué en `out.size() < rows_before`,
  // jamais vrai, donc `rows_before` reste utilisée -- elle SURVIVAIT à la
  // suite entière : le verdict « invalide » masquait un vrai trou.
  //
  // Et le trou est de tous les jours : aucun des seize autres cas n'a de
  // ligne LOGIQUEMENT VIDE, alors que c'est ainsi que tout fichier texte
  // sépare ses paragraphes. Escamoter la rangée vide ne perd pas seulement
  // un blanc : TOUTES les rangées suivantes remontent d'un cran, et la
  // correspondance rangée -> offset source -- la propriété même qui
  // justifie source_at() et text_in_range() (voir page.hpp) -- se met à
  // désigner le mauvais texte.
  PlainTextPage page("a\n\nb\n");
  Interrupt in;
  CHECK(page.layout(10, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(3));  // « a », la ligne VIDE, « b »

  Grid g = paint_grid(page, 0, 3);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("a"));
  CHECK_EQ(row_text(g, 1), std::string(10, ' '));  // vide, mais PLEINE
  CHECK_EQ(trim_trailing_spaces(row_text(g, 2)), std::string("b"));

  // LA CONSÉQUENCE QUI COÛTE, et c'est elle qui mord : le « b » est à
  // l'offset 3 de la source, et c'est la rangée 2 qui doit le dire. Sans
  // la rangée vide il remonte en rangée 1, et source_at(0, 2, 0) ne rend
  // plus rien du tout.
  const auto pos = page.source_at(0, 2, 0);
  REQUIRE(pos.has_value());
  CHECK_EQ(pos->offset, size_t(3));
  CHECK_EQ(page.text_in_range(*pos, SourcePos{pos->offset + 1}), std::string("b"));
}

// --- Tour de correction 1 : ruling T7-R3 et l'invariant de col_offset ---

TEST(web_page_layout_stops_inside_a_single_enormous_line) {
  // RULING T7-R3. Le poll PAR LIGNE de layout() ne se déclenche jamais sur
  // un document qui n'a AUCUN retour à la ligne -- un fichier minifié, une
  // ligne de journal énorme : deux entrées parfaitement ordinaires pour une
  // page de texte brut. La granularité de l'interruption est donc celle du
  // GLYPHE, pas celle de la ligne de texte.
  //
  // Une seule ligne logique, aucun '\n', et aucune espace non plus : le PIRE
  // cas, celui où le repli passe par la branche dégénérée et consommerait le
  // mot entier d'un seul tenant sans jamais rendre la main.
  const std::string source(20000, 'x');

  // SOURCE TOUJOURS VRAIE, jamais request_stop() : poll() ne consulte la
  // source qu'un passage sur kPollInterval (256), donc l'arrêt tombe après
  // ~256 glyphes. C'est la vraie mécanique de la tâche 6 qui est exercée, et
  // la mesure ne dépend d'AUCUNE horloge.
  Interrupt in([] { return true; });
  PlainTextPage page(source);
  CHECK(page.layout(10, in) == Halt::Stopped);

  // L'arrêt a été VU : sans poll dans la boucle de repli, layout() ne
  // consulte la source qu'une fois par ligne -- ici une seule fois pour tout
  // le document, donc jamais assez pour atteindre kPollInterval.
  CHECK(in.stopped());

  // ET C'EST LE DÉCODAGE LUI-MÊME QUI DOIT CÉDER, pas seulement le repli :
  // sur un document d'une seule ligne, le décodage parcourt le fichier
  // ENTIER avant que le repli ne commence. L'arrêt étant déjà armé, la
  // première consultation tombe au 256e glyphe, donc RIEN n'est mis en page
  // -- une seule rangée, vide, et pas les ~26 que produirait un décodage
  // mené à son terme avant que le repli ne s'arrête à son tour.
  CHECK_EQ(page.height(), uint32_t(1));
  Grid abandonnee = paint_grid(page, 0, 1);
  CHECK_EQ(trim_trailing_spaces(row_text(abandonnee, 0)), std::string());

  // ET LA PREUVE QUE CE N'EST PAS UN LAYOUT VIDE PAR ACCIDENT : la même
  // source, sans arrêt, produit bien ses 2000 rangées. Sans ce témoin, un
  // repli cassé rendrait le cas vert pour la mauvaise raison.
  PlainTextPage complete(source);
  Interrupt libre;
  CHECK(complete.layout(10, libre) == Halt::Done);
  CHECK_EQ(complete.height(), uint32_t(2000));
}

TEST(web_page_a_glyph_too_wide_for_the_viewport_maps_to_no_column) {
  // L'INVARIANT DE `Row::col_offset` : sa taille est la largeur RENDUE de la
  // rangée, donc <= cols_. La branche dégénérée ne flush() pas avant le
  // PREMIER glyphe d'une rangée (il n'y a rien à flusher), si bien qu'un
  // idéogramme seul dans un viewport d'UNE colonne y inscrivait DEUX
  // colonnes -- et la conséquence se voyait : paint() ne peut pas le
  // dessiner, mais source_at() le désignait quand même. Une cellule
  // sélectionnable et invisible, sur la correspondance même que ces deux
  // méthodes existent pour garantir.
  PlainTextPage page("\xe4\xb8\xad");  // "中", largeur 2
  Interrupt in;
  CHECK(page.layout(1, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(1));

  // paint() renonce (`x + w > cols_`) : la rangée est un blanc.
  Grid g = paint_grid(page, 0, 1);
  CHECK_EQ(row_text(g, 0), std::string(" "));

  // DONC source_at() ne doit désigner AUCUNE colonne : col_offset enregistre
  // exactement les colonnes que paint() remplira, ni plus ni moins.
  CHECK(!page.source_at(0, 0, 0).has_value());
  // Et surtout pas la colonne 1, qui n'existe pas dans un viewport d'une
  // seule colonne.
  CHECK(!page.source_at(1, 0, 0).has_value());
}

TEST(web_page_layout_stops_inside_a_single_line_of_many_short_words) {
  // MÊME RULING T7-R3, AUTRE FORME. Une seule ligne logique, mais faite de
  // milliers de mots COURTS : le repli n'y prend JAMAIS la branche dégénérée,
  // puisque chaque mot tient dans la largeur. Le poll de la coupe
  // caractère-par-caractère ne s'exécute donc pas une seule fois, et celui du
  // décodage a déjà rendu la main sans rien trouver. C'est le poll de la
  // boucle de repli elle-même qui est le seul recours, et lui seul.
  std::string source;
  for (int i = 0; i < 4000; ++i) source += "ab ";
  source.pop_back();  // aucun '\n', et pas d'espace finale

  // L'ARRÊT NE DOIT PAS TOMBER PENDANT LE DÉCODAGE, sinon le cas ne
  // prouverait rien du repli : la source n'est vraie qu'à partir de la
  // (consultations du décodage + 2)-ième consultation. Le décodage entier
  // passe donc sans s'arrêter, par construction et sans dépendre d'aucune
  // horloge.
  const size_t au_decodage = source.size() / Interrupt::kPollInterval;
  size_t vues = 0;
  Interrupt in([&] { return ++vues >= au_decodage + 2; });

  PlainTextPage page(source);
  CHECK(page.layout(10, in) == Halt::Stopped);
  CHECK(in.stopped());

  // Le témoin : la même source, sans arrêt, va jusqu'au bout.
  PlainTextPage complete(source);
  Interrupt libre;
  CHECK(complete.layout(10, libre) == Halt::Done);
  REQUIRE(complete.height() > uint32_t(1000));
  CHECK(page.height() < complete.height() / 2);
}

TEST(web_page_layout_stops_inside_a_single_gigantic_word) {
  // MÊME RULING, LA FORME LA PLUS HOSTILE : une seule ligne, un seul MOT,
  // aucune espace -- un fichier minifié. La boucle de repli ne tourne alors
  // qu'UNE SEULE fois : elle délègue le mot entier à la coupe
  // caractère-par-caractère et n'y revient plus. Son propre poll ne peut donc
  // rien attraper, et le poll DANS la coupe est le seul recours.
  const std::string source(20000, 'x');
  const size_t au_decodage = source.size() / Interrupt::kPollInterval;
  size_t vues = 0;
  Interrupt in([&] { return ++vues >= au_decodage + 2; });

  PlainTextPage page(source);
  CHECK(page.layout(10, in) == Halt::Stopped);
  CHECK(in.stopped());
  // 2000 rangées si rien ne l'interrompt ; l'arrêt tombe quelques centaines
  // de glyphes après le début de la coupe.
  CHECK(page.height() < uint32_t(400));
}

namespace {

// Une page dont le <meta charset> tombe DERRIÈRE le pré-balayage, avec un
// accent en windows-1252 (0xE9) APRÈS lui : lue en UTF-8, l'octet est mal
// formé et devient U+FFFD ; lue en windows-1252, c'est « é ».
std::string page_tardive() {
  std::string s = "<p>";
  s.append(text::kSniffBytes, 'x');
  s += "</p><meta charset=\"windows-1252\"><p>caf\xE9</p>";
  return s;
}

}  // namespace

TEST(web_page_html_a_late_meta_charset_restarts_the_decoding) {
  const std::optional<Url> base = parse_url("file:///p.html");
  REQUIRE(base.has_value());
  HtmlPage page(page_tardive(), /*charset_label=*/"", *base);
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.encoding_restarts_for_tests(), size_t{1});
  CHECK(page.text_in_range(SourcePos{0}, SourcePos{page.source_size_for_tests()})
            .find("café") != std::string::npos);
}

TEST(web_page_html_a_second_contradictory_meta_charset_is_ignored) {
  // ⚠️ CE CAS NE DISCRIMINE PAS `restarted_`, ET SON COMMENTAIRE PRÉTENDAIT LE
  // CONTRAIRE. Il annonçait « retirer le garde ne rend pas ce cas rouge : il
  // le rend ÉTERNEL » PUIS « le compteur ci-dessous rend le garde discriminé
  // par une ASSERTION plutôt que par une horloge » -- deux phrases qui ne
  // peuvent pas être vraies ensemble, puisqu'une boucle éternelle n'atteint
  // jamais l'assertion. Vérifié par mutation : `if (restarted_) return;`
  // retiré, cette fixture-ci laisse la suite à 0 échec.
  //
  // LA RAISON EST MÉCANIQUE, et c'est elle que ce cas épingle désormais :
  // après `restart_with()`, `parser_.emplace()` construit un TreeBuilder NEUF
  // dont `discovered_` repart à nullopt, et le verrou « LE PREMIER GAGNE » de
  // `TreeBuilder::note_encoding()` fait que la seconde passe retrouve LE MÊME
  // premier <meta>, égal cette fois au décodeur courant. La boucle converge
  // par POINT FIXE, sans `restarted_`. Le vrai discriminant du garde est le
  // cas suivant, qui casse ce point fixe.
  std::string s = "<p>";
  s.append(text::kSniffBytes, 'x');
  s += "</p><meta charset=\"windows-1252\"><p>caf\xE9</p>";
  s.append(text::kSniffBytes, 'y');
  s += "<meta charset=\"utf-8\"><p>fin</p>";
  const std::optional<Url> base = parse_url("file:///p.html");
  REQUIRE(base.has_value());
  HtmlPage page(s, "", *base);
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.encoding_restarts_for_tests(), size_t{1});   // UN, jamais deux
}

// LE VRAI DISCRIMINANT DE `restarted_`, ET LE POINT FIXE QU'IL CASSE.
//
// ⚠️ `note_encoding()` IGNORE UN <meta> DONT LE DÉCALAGE EST SOUS
// `kSniffBytes` -- et ce décalage est celui du FLUX DÉCODÉ, pas des octets
// bruts. Or les deux décodages n'ont pas la même longueur : windows-1252 rend
// DEUX octets UTF-8 pour chaque octet haut, tandis que l'UTF-8 valide passe à
// l'identique. Un même <meta> peut donc être AU-DELÀ du pré-balayage dans une
// passe et EN DEÇÀ dans l'autre -- et la seconde passe verrouille alors sur un
// <meta> DIFFÉRENT.
//
// Ici : en-tête de transport « windows-1252 », 400 « é » (800 octets bruts,
// UTF-8 valide), puis <meta charset="utf-8">, puis du remplissage, puis
// <meta charset="windows-1252">.
//   passe 1 (windows-1252) : les 800 octets rendent 1 600 octets décodés, le
//     premier <meta> est donc AU-DELÀ de 1 024 -> retenu -> utf-8 -> REDÉMARRE
//   passe 2 (utf-8)        : les mêmes 800 octets rendent 800 octets décodés,
//     le premier <meta> est EN DEÇÀ de 1 024 -> ignoré ; c'est le SECOND qui
//     est retenu -> windows-1252 -> REDÉMARRERAIT
// et l'on repart pour toujours. MESURÉ, garde retirée : la mise en page ne
// rend jamais la main (timeout 10 s -> rc=124), et sous Interrupt armée elle
// compte **1 347 redémarrages** au lieu d'un.
//
// ⚠️ IL ASSERTE LE COMPTEUR, PAS L'HORLOGE : l'Interrupt armée transforme la
// boucle éternelle en `Halt::Stopped`, ce qui rend l'assertion ATTEIGNABLE.
// Sans elle, le mutant ne « rougirait » que par le superviseur de délai --
// exactement le reproche que l'ancien commentaire s'adressait à lui-même.
TEST(web_page_html_two_metas_that_swap_places_between_passes_still_terminate) {
  std::string s;
  for (int i = 0; i < 400; ++i) s += "\xc3\xa9";   // UTF-8 VALIDE, 800 octets bruts
  s += "<meta charset=\"utf-8\">";
  s.append(400, 'z');
  s += "<meta charset=\"windows-1252\">";
  s += "<p>fin</p>";
  const std::optional<Url> base = parse_url("file:///p.html");
  REQUIRE(base.has_value());
  HtmlPage page(s, "windows-1252", *base);

  // LA BORNE QUI REND L'ASSERTION ATTEIGNABLE : 5 000 consultations de source
  // suffisent trois cents fois (la mise en page correcte en demande DIX).
  size_t consultations = 0;
  Interrupt in([&consultations] { return ++consultations > 5000; });
  const Halt h = page.layout(40, in);

  CHECK_EQ(page.encoding_restarts_for_tests(), size_t{1});
  CHECK(h == Halt::Done);                 // et elle a bien fini, sans l'arrêt
  CHECK(consultations < size_t(5000));    // l'arrêt n'a jamais eu à mordre
}

namespace {

// COMPTE RÉCURSIVEMENT, PILE EXPLICITE (même motif que
// ReadingModeBuilder::gather(), web/paint/reading_mode.cpp) : le <meta> de
// cette fixture n'est PAS un élément vide pour ce constructeur d'arbre --
// la règle 2 des éléments vides est la TÂCHE 6, pas celle-ci -- donc il
// s'ouvre et ne se referme JAMAIS, et le <p> qui le suit dans le balisage
// devient son ENFANT plutôt que son frère. Compter seulement les enfants
// DIRECTS de <body> manquerait donc ce <p>-là ; ce que ce cas vérifie
// (le vidage n'en laisse pas QUATRE derrière lui) ne dépend pas de la
// profondeur d'imbrication.
size_t compte_paragraphes(const dom::Document& doc, dom::NodeId racine) {
  size_t n = 0;
  std::vector<dom::NodeId> pile{racine};
  while (!pile.empty()) {
    const dom::NodeId cur = pile.back();
    pile.pop_back();
    if (doc.local_name(cur) == std::string_view("p")) ++n;
    for (std::optional<dom::NodeId> c = doc.first_child(cur); c; c = doc.next_sibling(*c)) {
      pile.push_back(*c);
    }
  }
  return n;
}

}  // namespace

TEST(web_page_html_the_restart_empties_the_tree_before_rebuilding) {
  // L'APPELANT DE PRODUCTION DE clear_children() ET DE remove(). Sans le
  // vidage, le premier passage laisse ses nœuds derrière lui et le document
  // porte DEUX fois le même bourrage.
  const std::optional<Url> base = parse_url("file:///p.html");
  REQUIRE(base.has_value());
  HtmlPage page(page_tardive(), "", *base);
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  const dom::Document& doc = page.document_for_tests();
  CHECK_EQ(compte_paragraphes(doc, doc.body()), size_t{2});   // le bourrage et « café », pas quatre
}

TEST(web_page_html_a_page_declared_by_transport_needs_no_restart) {
  const std::optional<Url> base = parse_url("file:///p.html");
  REQUIRE(base.has_value());
  HtmlPage page("<p>caf\xE9</p>", "iso-8859-1", *base);
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.encoding_restarts_for_tests(), size_t{0});
  CHECK(page.text_in_range(SourcePos{0}, SourcePos{page.source_size_for_tests()})
            .find("café") != std::string::npos);
}

TEST(web_page_html_a_late_meta_charset_agreeing_with_the_current_one_needs_no_restart) {
  // ⚠️ LE GARDE `*e == dec_.encoding()` DE maybe_restart_encoding(), discriminé
  // ICI et SEULEMENT ici : les trois autres cas de cette famille ne portent
  // soit AUCUN <meta> tardif (celui du dessus), soit un <meta> tardif que
  // `restarted_` a déjà court-circuité avant d'atteindre cette ligne (les
  // deux tests de contradiction). Un <meta charset> tardif qui RÉPÈTE
  // l'encodage déjà actif -- ici windows-1252 des DEUX côtés, transport ET
  // <meta> -- ne doit PAS redémarrer : sans ce test d'égalité, le moteur
  // reconstruirait tout l'arbre pour arriver EXACTEMENT au même encodage.
  std::string s = "<p>";
  s.append(text::kSniffBytes, 'x');
  s += "</p><meta charset=\"iso-8859-1\"><p>caf\xE9</p>";
  const std::optional<Url> base = parse_url("file:///p.html");
  REQUIRE(base.has_value());
  HtmlPage page(s, "iso-8859-1", *base);
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.encoding_restarts_for_tests(), size_t{0});
}

// ----------------------------------------------------------------------------
// TÂCHE 9 : <script> -- LA PAGE SUSPEND ET REPREND TOUTE SEULE.
// ----------------------------------------------------------------------------

TEST(web_page_html_a_page_with_two_scripts_finishes_its_layout) {
  // ⚠️ CE CAS DISCRIMINE PAR DÉPASSEMENT DE DÉLAI, PAS PAR ASSERTION.
  // Sans le `parser_->resume_after_script()` de la branche AwaitingScript,
  // pump() rend AwaitingScript sans consommer un octet, la boucle
  // `while (!parse_done_)` tourne pour toujours, et c'est le SUPERVISEUR
  // de tests/main.cpp qui rapporte l'échec (fail_timeout, 30 000 ms par
  // défaut, réglable par TERMOS_TEST_TIMEOUT_MS). Vérifier la
  // discrimination avec TERMOS_TEST_TIMEOUT_MS=5000 pour ne pas attendre
  // trente secondes vingt fois.
  const std::string src =
      "<html><head><title>T</title></head><body>"
      "<p>un</p><script>A</script><p>deux</p><script>B</script><p>trois</p>"
      "</body></html>";
  const std::optional<Url> base = parse_url("file:///var/tmp/p.html");
  REQUIRE(base.has_value());

  HtmlPage page(src, "", *base);
  Interrupt in;
  CHECK(page.layout(60, in) == Halt::Done);
  CHECK(page.height() > 0);

  Grid g;
  g.cols = 60;
  g.rows = 20;
  page.paint(g, 0, 20);
  // LE CONTENU, DANS L'ORDRE, ET RIEN D'AUTRE : aucune rangée de script.
  std::string tout;
  for (uint16_t y = 0; y < 20; ++y) {
    const std::string r = row_text(g, y);
    if (r.find_first_not_of(' ') == std::string::npos) continue;
    tout += r.substr(0, r.find_last_not_of(' ') + 1);
    tout += '|';
  }
  CHECK_EQ(tout, std::string("un|deux|trois|"));
}

TEST(web_page_html_a_stop_during_a_script_page_leaves_it_resumable) {
  // Halt::Stopped puis une seconde mise en page qui va au bout : la
  // suspension de script et l'interruption de courtoisie sont DEUX choses,
  // et les confondre laisserait un point d'insertion ouvert derrière.
  const std::string src = "<body><p>a</p><script>W</script><p>b</p></body>";
  const std::optional<Url> base = parse_url("file:///var/tmp/p.html");
  REQUIRE(base.has_value());

  HtmlPage page(src, "", *base);
  int appels = 0;
  Interrupt tot([&appels] { return ++appels >= 1; });
  const Halt h1 = page.layout(60, tot);
  Interrupt libre;
  const Halt h2 = page.layout(60, libre);
  CHECK(h1 == Halt::Stopped || h1 == Halt::Done);   // selon où le poll tombe
  CHECK(h2 == Halt::Done);
  CHECK(page.height() > 0);
}

TEST(web_page_plain_text_has_no_links_no_fragments_and_no_title) {
  // LES TROIS REPLIS, ÉPINGLÉS. Sans eux, un clic dans un fichier texte
  // naviguerait quelque part.
  PlainTextPage p("bonjour\nhttp://exemple.invalide/ ceci n'est pas un lien\n");
  Interrupt in;
  CHECK(p.layout(40, in) == Halt::Done);
  CHECK(!p.link_at(0, 0, 0).url.has_value());
  CHECK(!p.link_at(5, 1, 0).url.has_value());
  CHECK(!p.row_of_fragment("quoi").has_value());
  CHECK_EQ(std::string(p.title()), std::string(""));
}

TEST(web_page_html_link_at_resolves_a_relative_href_against_the_base) {
  const std::string src = "<body><p><a href=\"voisin.html\">suivre</a></p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/dossier/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);

  uint16_t x = 0, y = 0;
  REQUIRE(cellule_du_mot(p, 60, 10, "suivre", x, y));
  const std::optional<Url> u = p.link_at(x, y, 0).url;
  REQUIRE(u.has_value());
  // RÉSOLUE ICI, PAS CHEZ L'APPELANT : la base est Document::base_url(),
  // et RendererCore ne tient que l'URL DEMANDÉE.
  CHECK_EQ(u->serialize(), std::string("file:///var/tmp/dossier/voisin.html"));
}

TEST(web_page_html_link_at_climbs_to_the_anchor_from_a_nested_element) {
  // C'EST CE QUI REND CLIQUABLE LE <strong> À L'INTÉRIEUR D'UN <a>. Sans
  // la remontée par Document::parent(), la moitié des liens réels d'une
  // page seraient morts sur leur partie en gras.
  const std::string src =
      "<body><p><a href=\"cible.html\">avant <strong>GRAS</strong> apres</a></p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);

  uint16_t x = 0, y = 0;
  REQUIRE(cellule_du_mot(p, 60, 10, "GRAS", x, y));
  const std::optional<Url> u = p.link_at(x, y, 0).url;
  REQUIRE(u.has_value());
  CHECK_EQ(u->serialize(), std::string("file:///var/tmp/cible.html"));
}

TEST(web_page_html_link_at_answers_nothing_off_a_link) {
  const std::string src =
      "<body><p>ordinaire</p><p><a href=\"c.html\">lien</a></p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);
  uint16_t x = 0, y = 0;
  REQUIRE(cellule_du_mot(p, 60, 10, "ordinaire", x, y));
  CHECK(!p.link_at(x, y, 0).url.has_value());
  // Et une cellule sans aucun nœud (au-delà de la fin de la rangée).
  CHECK(!p.link_at(58, y, 0).url.has_value());
}

TEST(web_page_html_link_at_uses_the_scroll_the_way_paint_does) {
  // MÊME uint32_t scroll QUE paint() ET source_at(), ET POUR LA MÊME
  // RAISON : un uint16_t reproduirait le rebouclage silencieux au-delà de
  // la rangée 65 535 que la revue finale du J1 a corrigé.
  std::string src = "<body>";
  for (int i = 0; i < 200; ++i) src += "<p>bourrage</p>";
  src += "<p><a href=\"c.html\">final</a></p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);
  REQUIRE(p.height() > 20);

  // On défile jusqu'à voir « final », puis on clique dessus DANS LA
  // FENÊTRE : c'est link_at() qui rajoute scroll, pas l'appelant.
  const uint32_t defile = p.height() - 5;
  Grid g;
  g.cols = 60;
  g.rows = 5;
  p.paint(g, defile, 5);
  bool trouve = false;
  for (uint16_t y = 0; y < 5 && !trouve; ++y) {
    const std::string t = row_text(g, y);
    const size_t i = t.find("final");
    if (i == std::string::npos) continue;
    trouve = true;
    const std::optional<Url> u = p.link_at(static_cast<uint16_t>(i), y, defile).url;
    REQUIRE(u.has_value());
    CHECK_EQ(u->serialize(), std::string("file:///var/tmp/c.html"));
  }
  CHECK(trouve);
}

TEST(web_page_html_row_of_fragment_finds_the_element_and_says_no_otherwise) {
  std::string src = "<body><p>haut</p>";
  for (int i = 0; i < 40; ++i) src += "<p>remplissage</p>";
  src += "<p id=\"bas\">arrivee</p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);

  const std::optional<uint32_t> y = p.row_of_fragment("bas");
  REQUIRE(y.has_value());
  CHECK(*y > 0);
  // La rangée trouvée porte bien le texte visé.
  Grid g;
  g.cols = 60;
  g.rows = 3;
  p.paint(g, *y, 3);
  CHECK(row_text(g, 0).find("arrivee") != std::string::npos);

  // INTROUVABLE : nullopt, jamais une valeur plausible. C'est l'appelant
  // qui décide que ça veut dire scroll = 0 (§13).
  CHECK(!p.row_of_fragment("inexistant").has_value());
}

TEST(web_page_html_row_of_fragment_skips_decoration_columns_to_find_the_right_row) {
  // DIVERGENCE DÉCLARÉE (rapport de tâche) : le pseudocode du brief compare
  // `off >= sp->begin` SANS exclure `paint::kNoSource`. Une colonne de
  // décoration (ici, la puce de chaque <li>) porte kNoSource ==
  // static_cast<size_t>(-1), la plus grande valeur qu'un size_t puisse
  // prendre : la comparaison brute y est donc TOUJOURS vraie, quel que
  // soit sp->begin, et row_of_fragment() rendrait la rangée du PREMIER
  // <li> décoré rencontré -- pas celle de l'ancre visée. C'est exactement
  // le cas d'une table des matières en liste, l'exemple même du §12.2 de
  // la spec.
  const std::string src =
      "<body><ul><li>premier</li><li id=\"cible\">second</li></ul></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);
  REQUIRE(p.height() >= 2);

  uint16_t xp = 0, yp = 0, xs = 0, ys = 0;
  REQUIRE(cellule_du_mot(p, 60, static_cast<uint16_t>(p.height()), "premier", xp, yp));
  REQUIRE(cellule_du_mot(p, 60, static_cast<uint16_t>(p.height()), "second", xs, ys));
  REQUIRE(yp != ys);   // deux <li> distincts, sur des rangées distinctes

  const std::optional<uint32_t> y = p.row_of_fragment("cible");
  REQUIRE(y.has_value());
  CHECK_EQ(*y, static_cast<uint32_t>(ys));
}

TEST(web_page_html_title_is_the_real_one) {
  HtmlPage p("<html><head><title>Le vrai titre</title></head><body><p>x</p></body></html>",
             "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);
  CHECK_EQ(std::string(p.title()), std::string("Le vrai titre"));
  // ET LE CONTENU DE <title> N'EST PAS PEINT (§10.3) : il est tokenisé en
  // RCDATA, il vit dans le head, et rebuild() part de body().
  Grid g;
  g.cols = 60;
  g.rows = 10;
  p.paint(g, 0, 10);
  for (uint16_t y = 0; y < 10; ++y) {
    CHECK(row_text(g, y).find("Le vrai titre") == std::string::npos);
  }
}
