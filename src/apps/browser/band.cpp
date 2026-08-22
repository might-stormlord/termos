#include "apps/browser/band.hpp"

#include <cstddef>

namespace sshos {
namespace {

// Un libellé encadré de crochets et d'espaces, comme shell/Modal :
// « Fermer » devient « [ Fermer ] ». Fait ICI, une seule fois, pour que
// layout() -- qui MESURE -- et draw() -- qui PEINT -- ne puissent jamais en
// discuter deux versions différentes.
std::string bracket(const std::string& label) { return "[ " + label + " ]"; }

}  // namespace

void ErrorBand::layout(Rect row, std::string_view message,
                       const std::vector<std::string>& labels) {
  row_ = row;
  laid_out_ = true;
  message_ = std::string(message);

  buttons_.assign(labels.size(), BandButton{});
  for (size_t i = 0; i < labels.size(); ++i) buttons_[i].label = labels[i];

  // POSÉS DEPUIS LA DROITE, DANS L'ORDRE INVERSE : le DERNIER libellé de la
  // liste colle au bord droit du cadre, et chacun des précédents prend la
  // place à sa gauche, séparé par une colonne. Celui qui ne tient pas garde
  // son Rect{} par défaut (w == 0) -- NI DESSINÉ NI CLIQUABLE, jamais peint
  // hors du cadre -- et la colonne courante NE BOUGE PAS dans ce cas : le
  // suivant (plus à gauche dans la liste) tente sa chance dans la MÊME
  // fenêtre, plutôt que de laisser un trou repousser tout le reste vers la
  // gauche pour rien.
  int right = row.x + row.w - 1;
  for (int i = static_cast<int>(labels.size()) - 1; i >= 0; --i) {
    const size_t idx = static_cast<size_t>(i);
    const std::string libelle = bracket(labels[idx]);
    const int w = static_cast<int>(libelle.size());
    const int x = right - w + 1;
    if (w <= 0 || x < row.x) continue;
    buttons_[idx].rect = Rect{x, row.y, w, 1};
    // ⚠️ CE `- 2` EST UN CONTRAT, PLUS UNE ÉQUIVALENCE DÉCLARÉE (revue
    // finale du jalon 1, M1 de la tranche 4). Il l'a été, sous le nom
    // M2_band_gap_becomes_zero (campagne de la tâche 5), avec une
    // justification FAUSSE : elle affirmait que les deux formes laissent
    // « au moins une colonne pour ne jamais les faire se toucher ». Mesuré
    // à la sonde : sous `- 1`, l'interstice tombe à ZÉRO et la bande peint
    // « [ Attendre ][ Arreter ] » collés -- exactement ce que le nom de la
    // mutation annonçait, et exactement ce que le commentaire disait
    // impossible. La survie était réelle ; c'est l'argument qui ne l'était
    // pas, parce qu'aucun cas n'observait la largeur de l'interstice.
    // browser_band_always_leaves_a_column_between_two_buttons l'observe
    // désormais, et cette mutation meurt.
    right = x - 2;   // une colonne d'espace avant le bouton suivant
  }
}

void ErrorBand::draw(View v) const {
  // ÉQUIVALENCE DE MUTATION DÉCLARÉE ICI (campagne de la tâche 5,
  // M6_band_draw_ignores_laid_out) : retirer cette garde survit à la suite
  // filtrée, et c'est structurel, pas un trou de test -- tant que layout()
  // n'a jamais tourné, row_ vaut Rect{} (w == h == 0), message_ est vide et
  // buttons_ est vide, donc v.fill(row_, ...) ne touche aucune cellule
  // (bornes vides), v.text(..., message_, ...) écrit zéro caractère, et la
  // boucle sur buttons_ ne s'exécute pas : rien de tout cela ne peint quoi
  // que ce soit, avec ou sans le retour anticipé. La garde reste : c'est
  // elle qui DIT l'invariant à l'endroit où il compte, au lieu de le faire
  // dépendre d'un état initial qu'un futur constructeur pourrait changer
  // sans le remarquer (même raisonnement que Modal::min_width(), shell/
  // modal.cpp).
  if (!laid_out_) return;

  const Style barre{Color::def(), Color::def(), attr::Reverse};
  v.fill(row_, barre);
  v.text(row_.x + 1, row_.y, message_, barre);

  const Style bouton{Color::def(), Color::def(),
                     static_cast<uint16_t>(attr::Reverse | attr::Bold)};
  for (const BandButton& b : buttons_) {
    if (b.rect.w <= 0) continue;   // ne tient pas : jamais dessiné
    v.text(b.rect.x, b.rect.y, bracket(b.label), bouton);
  }
}

int ErrorBand::hit(int x, int y) const {
  // ÉQUIVALENCE DE MUTATION DÉCLARÉE ICI (campagne de la tâche 5,
  // M5_band_hit_ignores_laid_out) : retirer cette garde survit aussi, pour
  // la même raison structurelle que draw() ci-dessus -- buttons_ est vide
  // tant que layout() n'a jamais tourné (c'est elle, et elle seule, qui le
  // remplit), donc la boucle qui suit ne trouverait de toute façon jamais
  // rien à rendre. Gardée pour la même raison : dire l'invariant, pas le
  // déduire d'un état qu'aucune autre méthode ne garantit explicitement.
  if (!laid_out_) return -1;
  for (size_t i = 0; i < buttons_.size(); ++i) {
    if (buttons_[i].rect.w > 0 && buttons_[i].rect.contains(x, y)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

Rect ErrorBand::button_rect_for_tests(int i) const {
  if (i < 0 || static_cast<size_t>(i) >= buttons_.size()) return Rect{};
  return buttons_[static_cast<size_t>(i)].rect;
}

}  // namespace sshos
