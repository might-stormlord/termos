#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "render/cell.hpp"
#include "render/surface.hpp"

namespace sshos {

// LA BANDE D'UNE LIGNE qui apparaît quand le moteur est mort ou bloqué, avec
// ses boutons.
//
// ELLE VIT DANS L'App, PAS DANS LE MOTEUR (§6.5), et c'est la décision qui
// compte : un bouton « Recharger » dessiné par le processus qu'il doit
// relancer ne sert à rien.
//
// LA DISCIPLINE, ET ELLE N'EST PAS NÉGOCIABLE : layout() calcule UNE FOIS,
// draw() et hit() relisent la MÊME géométrie mémorisée. Le 20 août 2026,
// Modal dimensionnait son cadre pour ses boutons PAR DÉFAUT alors que
// cancel_rect() et confirm_rect() se posaient à partir des libellés RÉELS :
// « [ Plus tard ] » était peint sur le bureau, entièrement hors du cadre,
// zéro cellule cliquable, et hit() rendait Confirm sur presque toute la
// largeur -- un clic à côté lançait la réinstallation.
//
// ⚠️ Ce n'est PAS shell/Modal ni shell/Menu réutilisés, et c'est délibéré :
// Menu est le LANCEUR du bureau, avec sa boîte de recherche et son filtrage
// incrémental, et MenuItem n'a pas de colonne de raccourci. Lui en ajouter
// une toucherait les goldens du bureau. Ce qui est partagé, c'est la
// discipline ci-dessus, pas le code.
struct BandButton {
  std::string label;
  Rect rect;   // w == 0 : ne tient pas, donc ni dessiné ni cliquable
};

class ErrorBand {
 public:
  void layout(Rect row, std::string_view message, const std::vector<std::string>& labels);
  void draw(View v) const;

  // Indice du bouton sous (x, y), ou -1. Coordonnées de la VUE, les mêmes que
  // celles que draw() a reçues.
  [[nodiscard]] int hit(int x, int y) const;

  Rect button_rect_for_tests(int i) const;

 private:
  Rect row_{};
  bool laid_out_ = false;
  std::string message_;
  std::vector<BandButton> buttons_;
};

}  // namespace sshos
