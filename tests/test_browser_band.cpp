#include "apps/browser/band.hpp"

#include <string>
#include <vector>

#include "harness.hpp"
#include "render/surface.hpp"

using namespace sshos;

namespace {
std::vector<std::string> two_labels() { return {"Recharger", "Fermer"}; }
}  // namespace

TEST(browser_band_every_drawn_button_is_clickable_at_the_place_it_was_drawn) {
  // LA PROPRIÉTÉ QUI COMPTE, ET LA SEULE : pour CHAQUE cellule peinte d'un
  // bouton, hit() doit rendre ce bouton. C'est ce qu'un test « le bouton
  // existe » ne dit pas, et c'est exactement ce qui manquait à Modal.
  ErrorBand b;
  b.layout(Rect{0, 5, 40, 1}, "le moteur s'est arrete", two_labels());

  Surface s(40, 10);
  b.draw(s.root());

  for (int i = 0; i < static_cast<int>(two_labels().size()); ++i) {
    const Rect r = b.button_rect_for_tests(i);
    REQUIRE(r.w > 0);
    for (int x = r.x; x < r.x + r.w; ++x) {
      REQUIRE_EQ(b.hit(x, r.y), i);
    }
  }
}

TEST(browser_band_never_draws_a_button_outside_its_row) {
  // Le cas de Modal, transposé : des libellés longs sur une bande étroite.
  ErrorBand b;
  b.layout(Rect{0, 3, 24, 1}, "un message tres long qui ne tient pas",
           {"Reinstaller depuis GitHub", "Plus tard"});
  for (int i = 0; i < 2; ++i) {
    const Rect r = b.button_rect_for_tests(i);
    if (r.w == 0) continue;   // un bouton qui ne tient pas n'est PAS dessiné
    CHECK(r.x >= 0);
    CHECK(r.x + r.w <= 24);
  }
}

TEST(browser_band_always_leaves_a_column_between_two_buttons) {
  // LE TROU QU'UNE ÉQUIVALENCE DÉCLARÉE COUVRAIT (revue finale du jalon 1,
  // M1 de la tranche 4). `M2_band_gap_becomes_zero` -- remplacer le `- 2`
  // de layout() par `- 1` -- survivait bien à toute la suite, mais sa
  // JUSTIFICATION était fausse : elle affirmait que les deux formes
  // laissent « au moins une colonne pour ne jamais les faire se toucher ».
  // Mesuré : sous le mutant, l'interstice tombe à ZÉRO et la bande peint
  // « [ Attendre ][ Arreter ] » collés. Aucun cas ne l'observait ; celui-ci
  // le fait, et l'équivalence disparaît avec.
  ErrorBand b;
  b.layout(Rect{0, 5, 40, 1}, "le moteur s'est arrete", two_labels());

  const Rect gauche = b.button_rect_for_tests(0);
  const Rect droite = b.button_rect_for_tests(1);
  REQUIRE(gauche.w > 0);
  REQUIRE(droite.w > 0);
  const int interstice = droite.x - (gauche.x + gauche.w);
  CHECK_EQ(interstice, 1);

  // ET CE N'EST PAS QU'UNE GÉOMÉTRIE : la colonne entre les deux boutons
  // n'appartient à AUCUN d'eux, donc un clic dessus ne déclenche rien.
  Surface s(40, 10);
  b.draw(s.root());
  CHECK_EQ(b.hit(gauche.x + gauche.w, gauche.y), -1);
}

TEST(browser_band_hit_misses_everywhere_no_button_was_drawn) {
  ErrorBand b;
  b.layout(Rect{0, 5, 40, 1}, "message", two_labels());
  CHECK_EQ(b.hit(0, 5), -1);      // sur le message
  CHECK_EQ(b.hit(20, 4), -1);     // au-dessus de la bande
  CHECK_EQ(b.hit(20, 6), -1);     // en dessous
}

// TROUVÉ PAR LA CAMPAGNE DE MUTATION, PAS DANS LE PLAN : aucun des trois cas
// ci-dessus n'appelle draw() sur une géométrie où un bouton ne tient pas --
// seul button_rect_for_tests() y est vérifié. Un bouton qui ne tient pas
// garde un Rect{} par défaut (x=0, y=0, w=0) ; si draw() ne vérifiait pas
// w > 0 avant de peindre, il écrirait le libellé à la ligne 0, colonne 0 --
// potentiellement PAR-DESSUS une tout autre rangée que celle de la bande.
TEST(browser_band_draw_never_paints_a_button_that_does_not_fit) {
  ErrorBand b;
  b.layout(Rect{0, 3, 24, 1}, "message", {"Reinstaller depuis GitHub", "Plus tard"});
  Surface s(24, 10);
  b.draw(s.root());
  for (int y = 0; y < 10; ++y) {
    CHECK(s.text_row(y).find("Reinstaller") == std::string::npos);
  }
}

// TROUVÉ PAR LA CAMPAGNE DE MUTATION, PAS DANS LE PLAN : aucun des cas
// ci-dessus ne fixe la POSITION du bouton le plus à droite, seulement sa
// cohérence avec hit() -- un décalage d'une colonne dans la formule qui le
// pose (`right - w + 1` contre `right - w`) survivait à tous. La bonne
// formule colle le DERNIER bouton EXACTEMENT contre le bord droit du cadre,
// sans gaspiller sa dernière colonne.
TEST(browser_band_the_rightmost_button_touches_the_right_edge_of_the_row) {
  ErrorBand b;
  b.layout(Rect{0, 5, 40, 1}, "message", two_labels());
  const Rect dernier = b.button_rect_for_tests(1);   // "Fermer", le plus à droite
  REQUIRE(dernier.w > 0);
  CHECK_EQ(dernier.x + dernier.w, 40);
}

TEST(browser_band_without_layout_is_inert) {
  // Ni dessin, ni clic. Une bande qui répondrait à hit() avant d'avoir été
  // disposée rendrait un bouton cliquable là où rien n'est peint -- le
  // défaut de Modal à l'envers, et tout aussi mauvais.
  ErrorBand b;
  Surface s(20, 4);
  b.draw(s.root());
  CHECK_EQ(s.text_row(0).find_first_not_of(' '), std::string::npos);
  CHECK_EQ(b.hit(3, 0), -1);
}
