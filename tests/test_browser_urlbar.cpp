#include "apps/browser/urlbar.hpp"

#include <string>

#include "harness.hpp"
#include "render/surface.hpp"
#include "render/width.hpp"

using namespace sshos;

namespace {

// Un evenement de frappe pour une lettre ASCII simple, sur le modele de ce
// que le parseur d'entree produit pour une touche imprimable (voir
// input/parser.cpp) -- pas besoin de reproduire tout le pipeline ici,
// UrlBar::on_key() ne regarde que k.key/k.ch.
KeyEvent char_key(char32_t ch) { return KeyEvent{Key::Char, ch, 0}; }

}  // namespace

TEST(browser_urlbar_without_layout_is_inert) {
  // MEME CAS QUE browser_band_without_layout_is_inert (band.cpp/tache 5) :
  // ni dessin, ni clic, tant que layout() n'a jamais tourne -- une barre
  // qui repondrait a une question avant d'avoir ete disposee rendrait un
  // bouton cliquable la ou rien n'est peint (l'inverse du defaut de Modal,
  // et tout aussi mauvais). Balaye TOUTE la Surface, pas une seule
  // coordonnee : un dessin qui deborderait ailleurs qu'a la rangee visee
  // ne serait pas vu par un test qui ne regarderait qu'elle.
  UrlBar bar;
  Surface s(40, 10);
  bar.draw(s.root(), "file:///etc/os-release", /*loading=*/false);
  for (int y = 0; y < 10; ++y) {
    CHECK(s.text_row(y).find_first_not_of(' ') == std::string::npos);
  }
  for (int x = 0; x < 40; ++x) {
    for (int y = 0; y < 10; ++y) CHECK(bar.hit(x, y) == UrlBar::Hit::None);
  }
}

TEST(browser_urlbar_every_drawn_button_is_clickable_where_it_was_drawn) {
  // LA PROPRIETE CENTRALE, LA MEME QUE POUR ErrorBand : pour CHAQUE cellule
  // peinte d'un bouton, hit() doit rendre CE bouton -- pas son voisin, pas
  // -1. Balaye les trois boutons fixes (back, forward, reload/stop) dans
  // les deux etats de `loading`.
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  Surface s(40, 10);

  bar.draw(s.root(), "file:///etc/os-release", /*loading=*/false);
  const Rect back = bar.back_rect_for_tests();
  const Rect forward = bar.forward_rect_for_tests();
  const Rect reload = bar.reload_stop_rect_for_tests();
  REQUIRE(back.w > 0);
  REQUIRE(forward.w > 0);
  REQUIRE(reload.w > 0);

  for (int x = back.x; x < back.x + back.w; ++x) {
    CHECK(bar.hit(x, back.y) == UrlBar::Hit::Back);
  }
  for (int x = forward.x; x < forward.x + forward.w; ++x) {
    CHECK(bar.hit(x, forward.y) == UrlBar::Hit::Forward);
  }
  for (int x = reload.x; x < reload.x + reload.w; ++x) {
    CHECK(bar.hit(x, reload.y) == UrlBar::Hit::Reload);
  }

  // Le MEME emplacement, une fois REPEINT en chargement, doit repondre
  // Stop -- hit() suit ce qui est REELLEMENT peint, pas un etat suppose.
  bar.draw(s.root(), "file:///etc/os-release", /*loading=*/true);
  for (int x = reload.x; x < reload.x + reload.w; ++x) {
    CHECK(bar.hit(x, reload.y) == UrlBar::Hit::Stop);
  }
}

// LE BALAYAGE COMPLET, POUR NE RIEN LAISSER A L'INSPECTION (revue de la
// tache 10, minor 1) : le cas ci-dessus ne balaie que les boutons ; celui-ci
// balaie TOUTE la rangee, colonne par colonne, y compris les blancs
// cosmetiques entre deux boutons (voir layout()) -- qui doivent rendre
// Hit::None, pas juste "ne pas etre un bouton par elimination". La chaine
// de if exclusifs de hit() le garantit par construction, mais ce cas le
// PROUVE plutot que de le laisser tenir par lecture du code.
TEST(browser_urlbar_every_column_of_the_row_is_accounted_for) {
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  Surface s(40, 10);
  bar.draw(s.root(), "file:///etc/os-release", /*loading=*/false);

  const Rect back = bar.back_rect_for_tests();
  const Rect forward = bar.forward_rect_for_tests();
  const Rect reload = bar.reload_stop_rect_for_tests();
  const Rect text = bar.text_rect_for_tests();
  REQUIRE(back.w > 0);
  REQUIRE(forward.w > 0);
  REQUIRE(reload.w > 0);
  REQUIRE(text.w > 0);

  for (int x = 0; x < 40; ++x) {
    UrlBar::Hit attendu = UrlBar::Hit::None;
    if (x >= back.x && x < back.x + back.w) attendu = UrlBar::Hit::Back;
    else if (x >= forward.x && x < forward.x + forward.w) attendu = UrlBar::Hit::Forward;
    else if (x >= reload.x && x < reload.x + reload.w) attendu = UrlBar::Hit::Reload;
    else if (x >= text.x && x < text.x + text.w) attendu = UrlBar::Hit::Text;
    CHECK(bar.hit(x, 0) == attendu);
  }

  // LES BLANCS COSMETIQUES EUX-MEMES, NOMMES : au moins une colonne separe
  // chaque paire de boutons consecutifs, et chacune rend None.
  CHECK(bar.hit(back.x + back.w, 0) == UrlBar::Hit::None);
  CHECK(bar.hit(forward.x + forward.w, 0) == UrlBar::Hit::None);
  CHECK(bar.hit(reload.x + reload.w, 0) == UrlBar::Hit::None);
}

TEST(browser_urlbar_stop_is_absent_when_nothing_is_loading) {
  // Un bouton qui ne fait rien ne doit pas etre peint (meme regle que
  // ErrorBand pour un libelle qui ne tient pas) : hors chargement,
  // l'emplacement repond Reload, jamais Stop.
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  Surface s(40, 10);
  bar.draw(s.root(), "file:///etc/os-release", /*loading=*/false);

  const Rect slot = bar.reload_stop_rect_for_tests();
  REQUIRE(slot.w > 0);
  CHECK(bar.hit(slot.x, slot.y) != UrlBar::Hit::Stop);
  CHECK(bar.hit(slot.x, slot.y) == UrlBar::Hit::Reload);
}

TEST(browser_urlbar_reload_is_absent_while_loading) {
  // Symetrique du cas ci-dessus : pendant un chargement, le MEME
  // emplacement ne doit plus repondre Reload -- relancer un chargement en
  // cours n'a pas de sens tant qu'on ne l'a pas d'abord arrete.
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  Surface s(40, 10);
  bar.draw(s.root(), "file:///etc/os-release", /*loading=*/true);

  const Rect slot = bar.reload_stop_rect_for_tests();
  REQUIRE(slot.w > 0);
  CHECK(bar.hit(slot.x, slot.y) != UrlBar::Hit::Reload);
  CHECK(bar.hit(slot.x, slot.y) == UrlBar::Hit::Stop);
}

TEST(browser_urlbar_back_and_forward_are_always_clickable_even_without_history) {
  // « Au J1 : grise, l'historique arrive au J7 » (brief, tache 10) decrit
  // l'ASPECT, pas la cliquabilite : contrairement a Stop, rien dans le
  // brief ne dit que Back/Forward doivent disparaitre. Ils restent peints
  // et cliquables ; c'est WebApp::on_mouse() qui, lui, ne fait rien de ce
  // clic tant qu'il n'y a pas d'historique (voir test_browser.cpp).
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  Surface s(40, 10);
  bar.draw(s.root(), "file:///etc/os-release", /*loading=*/false);

  const Rect back = bar.back_rect_for_tests();
  const Rect forward = bar.forward_rect_for_tests();
  REQUIRE(back.w > 0);
  REQUIRE(forward.w > 0);
  CHECK(bar.hit(back.x, back.y) == UrlBar::Hit::Back);
  CHECK(bar.hit(forward.x, forward.y) == UrlBar::Hit::Forward);
}

TEST(browser_urlbar_text_hit_covers_the_whole_remaining_width) {
  // « elle prend toute la largeur disponible » (brief) : y compris le
  // blanc de fin quand l'URL affichee est plus courte que le champ --
  // cliquer la doit quand meme ouvrir l'edition, comme dans un vrai
  // navigateur.
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  Surface s(40, 10);
  bar.draw(s.root(), "court", /*loading=*/false);

  const Rect text = bar.text_rect_for_tests();
  REQUIRE(text.w > 0);
  for (int x = text.x; x < text.x + text.w; ++x) {
    CHECK(bar.hit(x, text.y) == UrlBar::Hit::Text);
  }
}

TEST(browser_urlbar_never_draws_a_button_outside_the_row) {
  // Le cas de Modal, transpose : des rangees trop etroites pour tout
  // contenir. Chaque largeur de 0 a 6 exerce une transition differente de
  // la geometrie (aucun bouton, puis back seul, puis back+forward...).
  for (int w = 0; w <= 6; ++w) {
    UrlBar bar;
    bar.layout(Rect{2, 3, w, 1});
    const Rect rects[] = {bar.back_rect_for_tests(), bar.forward_rect_for_tests(),
                          bar.reload_stop_rect_for_tests(), bar.text_rect_for_tests()};
    for (const Rect& r : rects) {
      if (r.w == 0) continue;   // ne tient pas : jamais dessine (verifie plus bas)
      CHECK(r.x >= 2);
      CHECK(r.x + r.w <= 2 + w);
    }
  }
}

// TROUVE PAR LA CAMPAGNE DE MUTATION, PAS DANS LE PLAN (M3) : le cas
// ci-dessus ne verifie QUE les boutons qui ne tiennent pas -- jamais qu'un
// bouton qui DEVRAIT tenir tient reellement. `x + 1 > right_bound` mute en
// `x + 1 >= right_bound` rejette a tort le DERNIER bouton qui tient tout
// juste (le cas Modal, a l'envers : un bouton qui devrait etre peint et
// cliquable disparait). Meme lecon que §15.7 des contraintes : le rouge
// d'un cas POSITIF ne prouve rien, c'est le cas NEGATIF -- ici, la largeur
// EXACTE ou chaque bouton tient tout juste -- qu'il faut voir echouer.
TEST(browser_urlbar_each_button_fits_at_the_exact_width_it_needs) {
  UrlBar bar;

  bar.layout(Rect{0, 0, 1, 1});   // pile la place du premier
  CHECK(bar.back_rect_for_tests().w > 0);
  CHECK(bar.forward_rect_for_tests().w == 0);
  CHECK(bar.reload_stop_rect_for_tests().w == 0);

  bar.layout(Rect{0, 0, 3, 1});   // pile la place des deux premiers
  CHECK(bar.back_rect_for_tests().w > 0);
  CHECK(bar.forward_rect_for_tests().w > 0);
  CHECK(bar.reload_stop_rect_for_tests().w == 0);

  bar.layout(Rect{0, 0, 5, 1});   // pile la place des trois boutons
  CHECK(bar.back_rect_for_tests().w > 0);
  CHECK(bar.forward_rect_for_tests().w > 0);
  CHECK(bar.reload_stop_rect_for_tests().w > 0);
}

TEST(browser_urlbar_draw_never_paints_outside_a_narrow_row) {
  // TROUVE PAR LE MEME RAISONNEMENT QUE band.hpp (voir son historique) :
  // verifier button_rect_for_tests() ne prouve rien sur ce que draw()
  // peint REELLEMENT. Une rangee de largeur 1 ne laisse de la place qu'a
  // `<` ; rien d'autre ne doit apparaitre nulle part sur la Surface.
  UrlBar bar;
  bar.layout(Rect{0, 5, 1, 1});
  Surface s(20, 10);
  bar.draw(s.root(), "file:///etc/os-release", /*loading=*/false);
  for (int y = 0; y < 10; ++y) {
    CHECK(s.text_row(y).find("os-release") == std::string::npos);
  }
}

TEST(browser_urlbar_opens_the_edit_on_a_click_in_the_text) {
  // hit() est une question PURE (const, sans effet de bord) : ce cas
  // exerce la recette d'integration que WebApp::on_mouse() applique
  // reellement -- un clic sur Hit::Text appelle begin_edit(url courante).
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  const Rect text = bar.text_rect_for_tests();
  REQUIRE(text.w > 0);

  const std::string courante = "file:///etc/os-release";
  REQUIRE(bar.hit(text.x, text.y) == UrlBar::Hit::Text);
  bar.begin_edit(courante);
  CHECK(bar.editing());
  CHECK_EQ(std::string(bar.edit_buffer_for_tests()), courante);
}

TEST(browser_urlbar_begin_edit_starts_from_the_given_current_url) {
  UrlBar bar;
  bar.begin_edit("https://example.invalid/chemin");
  CHECK_EQ(std::string(bar.edit_buffer_for_tests()), "https://example.invalid/chemin");
}

// TROUVE PAR LA CAMPAGNE DE MUTATION, PAS DANS LE PLAN (M6) : un bug
// ordinaire et visible de l'utilisateur, pas une equivalence -- une
// soumission jamais relevee (take_submitted() pas encore appele) ne doit
// PAS ressurgir une fois qu'une NOUVELLE edition a commence. Reproduit
// directement sur la classe (sans passer par WebApp, qui draine
// systematiquement apres chaque on_key() -- voir browser.cpp) : c'est la
// classe elle-meme qui doit tenir cet invariant, pas la discipline d'un
// appelant particulier, sans quoi un futur second appelant (le menu
// contextuel, un raccourci) pourrait le violer en silence.
TEST(browser_urlbar_a_stale_submission_does_not_survive_a_new_edit) {
  UrlBar bar;
  bar.begin_edit("file:///a");
  bar.on_key(char_key(U'x'));
  bar.on_key(KeyEvent{Key::Enter, 0, 0});   // soumet "x", jamais relevee

  bar.begin_edit("file:///b");   // une SECONDE edition commence
  CHECK(!bar.take_submitted().has_value());
}

TEST(browser_urlbar_escape_cancels_without_navigating) {
  UrlBar bar;
  bar.begin_edit("file:///etc/os-release");
  bar.on_key(char_key(U'x'));
  bar.on_key(KeyEvent{Key::Escape, 0, 0});

  CHECK(!bar.editing());
  CHECK(!bar.take_submitted().has_value());
}

// TROUVE PAR LA CAMPAGNE DE MUTATION, REVUE ROUND 1 (R4) : le cas
// ci-dessus verifie editing()/take_submitted(), jamais ce qu'il reste dans
// le tampon -- une regression qui laisserait Echap ne PLUS vider edit_buf_
// (par ex. si Escape cessait un jour de passer par cancel_edit()) survivait
// donc en silence.
TEST(browser_urlbar_escape_clears_the_buffer_too) {
  UrlBar bar;
  bar.begin_edit("file:///etc/os-release");
  bar.on_key(char_key(U'x'));
  bar.on_key(KeyEvent{Key::Escape, 0, 0});

  CHECK(bar.edit_buffer_for_tests().empty());
}

// TROUVE PAR LA CAMPAGNE DE MUTATION, REVUE ROUND 1 (R3) : retirer
// `edit_buf_.clear()` de cancel_edit() (l'annulation appelee par un clic,
// ruling T10-R1) survivait de la meme facon -- rien ne relisait
// edit_buffer_for_tests() apres une annulation SANS begin_edit() a la
// suite. Meme raison que le cas juste au-dessus, pour l'autre
// declencheur de la meme methode.
TEST(browser_urlbar_cancel_edit_clears_the_buffer_too) {
  UrlBar bar;
  bar.begin_edit("file:///etc/os-release");
  bar.on_key(char_key(U'x'));
  bar.cancel_edit();

  CHECK(!bar.editing());
  CHECK(bar.edit_buffer_for_tests().empty());
  CHECK(!bar.take_submitted().has_value());
}

TEST(browser_urlbar_enter_submits_once_and_only_once) {
  UrlBar bar;
  bar.begin_edit("file:///etc/os-release");
  // Le PREMIER caractere remplace le texte preselectionne (voir le cas
  // dedie ci-dessous) ; les suivants s'ajoutent normalement.
  bar.on_key(char_key(U'x'));
  bar.on_key(char_key(U'y'));
  bar.on_key(char_key(U'z'));
  bar.on_key(KeyEvent{Key::Enter, 0, 0});

  CHECK(!bar.editing());
  const std::optional<std::string> premier = bar.take_submitted();
  REQUIRE(premier.has_value());
  CHECK_EQ(*premier, std::string("xyz"));

  // UN SECOND APPEL SANS RIEN ENTRE-DEUX NE RESOUMET RIEN : sans quoi
  // interroger deux fois la meme barre navigerait deux fois vers la meme
  // adresse.
  CHECK(!bar.take_submitted().has_value());
}

TEST(browser_urlbar_typing_after_begin_edit_replaces_the_preselected_text) {
  // « texte PRESELECTIONNE » (brief) : le premier caractere tape remplace
  // toute l'adresse au lieu de l'allonger -- exactement le geste qui
  // permet de cliquer la barre puis de taper une adresse neuve sans
  // devoir d'abord tout effacer a la main, comme dans un vrai navigateur.
  UrlBar bar;
  bar.begin_edit("file:///etc/os-release");
  bar.on_key(char_key(U'h'));
  CHECK_EQ(std::string(bar.edit_buffer_for_tests()), "h");

  bar.on_key(char_key(U't'));
  bar.on_key(char_key(U't'));
  bar.on_key(char_key(U'p'));
  CHECK_EQ(std::string(bar.edit_buffer_for_tests()), "http");
}

TEST(browser_urlbar_backspace_on_the_preselected_text_clears_it_entirely) {
  // Meme "texte preselectionne" que ci-dessus, cote Retour arriere : sur
  // un vrai navigateur, Retour arriere sur une adresse entierement
  // selectionnee l'efface d'un coup, pas seulement son dernier caractere.
  UrlBar bar;
  bar.begin_edit("file:///etc/os-release");
  bar.on_key(KeyEvent{Key::Backspace, 0, 0});
  CHECK(bar.edit_buffer_for_tests().empty());
}

TEST(browser_urlbar_backspace_removes_one_codepoint_not_one_byte) {
  // Meme garde que Terminal::rename_key()/path_key() : retirer un octet de
  // continuation UTF-8 laisserait une sequence a moitie coupee.
  UrlBar bar;
  bar.begin_edit("");
  bar.on_key(char_key(U'e'));
  bar.on_key(char_key(U'é'));  // 'e' accent aigu, deux octets en UTF-8
  bar.on_key(KeyEvent{Key::Backspace, 0, 0});
  bar.on_key(KeyEvent{Key::Enter, 0, 0});

  const std::optional<std::string> soumis = bar.take_submitted();
  REQUIRE(soumis.has_value());
  CHECK_EQ(*soumis, std::string("e"));
}

TEST(browser_urlbar_on_key_is_ignored_outside_edit_mode) {
  // Une frappe qui arriverait alors qu'on n'edite pas ne doit rien faire :
  // WebApp ne doit pas avoir a se souvenir lui-meme de ne jamais appeler
  // on_key() hors edition, la garde vit ICI.
  UrlBar bar;
  bar.on_key(char_key(U'x'));
  bar.on_key(KeyEvent{Key::Enter, 0, 0});
  CHECK(!bar.editing());
  CHECK(!bar.take_submitted().has_value());
}

TEST(browser_urlbar_cursor_sits_at_the_end_of_what_is_typed) {
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  const Rect text = bar.text_rect_for_tests();
  REQUIRE(text.w > 0);

  bar.begin_edit("abc");
  Pos out{};
  REQUIRE(bar.cursor(out));
  CHECK_EQ(out.y, text.y);
  CHECK_EQ(out.x, text.x + 3);

  // LE PREMIER CARACTERE REMPLACE LE TEXTE PRESELECTIONNE (voir le cas
  // dedie) : le tampon devient "d", pas "abcd", et le curseur suit.
  bar.on_key(char_key(U'd'));
  REQUIRE(bar.cursor(out));
  CHECK_EQ(out.x, text.x + 1);

  // LES SUIVANTS S'AJOUTENT NORMALEMENT.
  bar.on_key(char_key(U'e'));
  REQUIRE(bar.cursor(out));
  CHECK_EQ(out.x, text.x + 2);
}

// TROUVE PAR LA CAMPAGNE DE MUTATION, PAS DANS LE PLAN (M9) : un bug
// ordinaire, pas une equivalence, et deja vu une fois sur ce projet --
// §9 bis en recense un ("le bureau n'affichait aucun curseur nulle part").
// Une adresse plus longue que le champ ne doit JAMAIS placer le curseur
// hors de la View : sans la borne `std::min(..., text_.w - 1)`, il sortirait
// du champ ET de la Surface elle-meme (ici, largeur 40).
TEST(browser_urlbar_cursor_stays_inside_the_field_for_a_url_longer_than_it) {
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  const Rect text = bar.text_rect_for_tests();
  REQUIRE(text.w > 0);

  bar.begin_edit("");
  for (int i = 0; i < text.w + 10; ++i) bar.on_key(char_key(U'a'));

  Pos out{};
  REQUIRE(bar.cursor(out));
  CHECK_EQ(out.x, text.x + text.w - 1);
  CHECK(out.x < text.x + text.w);   // jamais hors du champ...
  CHECK(out.x < 40);                // ...ni de la Surface elle-meme
}

TEST(browser_urlbar_cursor_is_absent_outside_edit_mode) {
  UrlBar bar;
  bar.layout(Rect{0, 0, 40, 1});
  Pos out{};
  CHECK(!bar.cursor(out));
}

TEST(browser_urlbar_falls_back_to_ascii_without_utf8) {
  // Repli COMPLET, pas un geste symbolique : les GLYPHES eux-memes
  // changent, verifies au point de code pres (pas seulement "un caractere
  // non-ASCII a disparu").
  UrlBar utf8(/*ascii_only=*/false);
  UrlBar ascii(/*ascii_only=*/true);
  utf8.layout(Rect{0, 0, 40, 1});
  ascii.layout(Rect{0, 0, 40, 1});

  Surface su(40, 10);
  Surface sa(40, 10);
  utf8.draw(su.root(), "file:///etc/os-release", /*loading=*/false);
  ascii.draw(sa.root(), "file:///etc/os-release", /*loading=*/false);

  const Rect reload = utf8.reload_stop_rect_for_tests();
  REQUIRE(reload.w > 0);
  REQUIRE_EQ(reload.x, ascii.reload_stop_rect_for_tests().x);

  const char32_t glyphe_utf8 = su.at(reload.x, reload.y).ch;
  const char32_t glyphe_ascii = sa.at(reload.x, reload.y).ch;
  CHECK(glyphe_utf8 > 0x7F);      // un vrai glyphe Unicode, non-ASCII
  CHECK(glyphe_ascii <= 0x7F);    // et son repli est bien du pur ASCII
  CHECK(glyphe_utf8 != glyphe_ascii);

  // Meme verification pour Stop, l'autre glyphe qui bascule.
  utf8.draw(su.root(), "file:///etc/os-release", /*loading=*/true);
  ascii.draw(sa.root(), "file:///etc/os-release", /*loading=*/true);
  const char32_t stop_utf8 = su.at(reload.x, reload.y).ch;
  const char32_t stop_ascii = sa.at(reload.x, reload.y).ch;
  CHECK(stop_utf8 > 0x7F);
  CHECK(stop_ascii <= 0x7F);
  CHECK(stop_utf8 != stop_ascii);
}

TEST(browser_urlbar_glyphs_are_exactly_one_cell_wide_even_if_ambiguous_is_forced_wide) {
  // LA LECON DU 19 AOUT (U+2699, une ou deux colonnes selon le terminal) :
  // chaque glyphe retenu ici a ete verifie HORS des tables kZero/
  // kAmbiguous/kWide de render/width.cpp (voir le rapport de la tache 10),
  // donc char_width() doit rendre 1 pour chacun, MEME quand le profil
  // ambigu est force en pleine chasse -- ce que ce cas prouve plutot que
  // suppose, en restaurant l'etat global juste apres.
  const bool avant = ambiguous_wide();
  set_ambiguous_wide(true);

  UrlBar utf8(/*ascii_only=*/false);
  utf8.layout(Rect{0, 0, 40, 1});
  Surface s(40, 10);
  utf8.draw(s.root(), "u", /*loading=*/false);
  const Rect reload = utf8.reload_stop_rect_for_tests();
  const Rect forward = utf8.forward_rect_for_tests();
  REQUIRE(reload.w > 0);
  REQUIRE(forward.w > 0);
  // La colonne juste apres reload/stop doit rester celle du prochain
  // element (le texte) : si le glyphe avait pris deux cellules, cette
  // colonne serait devenue une cellule de continuation.
  CHECK(char_width(s.at(reload.x, reload.y).ch) == 1);
  CHECK(char_width(s.at(forward.x, forward.y).ch) == 1);

  set_ambiguous_wide(avant);
}
