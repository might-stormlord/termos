#pragma once

#include <cstddef>
#include <functional>

namespace sshos::web {

// LA COUTURE D'INTERRUPTION. Passée PAR RÉFÉRENCE dans toute boucle longue
// dès la première ligne : Loader::poll, l'analyse, la mise en page,
// l'interprète.
//
// Le moteur a LE DROIT de bloquer -- c'est la décision 3.3, et c'est ce qui
// lui permet de faire du DNS, que le démon ne pourrait pas faire du tout.
// Mais « Stop », naviguer ailleurs, redimensionner et fermer doivent aboutir.
//
// LA SOURCE EST INJECTÉE, et rend vrai quand un arrêt a été demandé. En
// production elle draine le socketpair ; dans un test c'est une lambda. Elle
// n'est consultée qu'un passage sur kPollInterval, ce qui rend stopped()
// gratuit dans le corps chaud d'une boucle.
class Interrupt {
 public:
  using Source = std::function<bool()>;

  // Une Interrupt SANS source ne s'arrête jamais, et c'est le bon défaut :
  // un appelant qui oublie d'en fournir une obtient le comportement d'avant
  // cette classe, pas un moteur qui s'arrête tout seul.
  explicit Interrupt(Source src = {});

  // A APPELER DANS TOUTE BOUCLE LONGUE.
  void poll();

  // ARME L'ARRÊT. La Source et cette méthode ne font PAS le même travail, et
  // il faut les deux : la Source est la POMPE -- elle lit le socketpair sans
  // bloquer pendant qu'un travail long tourne, ce qui est la seule façon
  // qu'un Stop parvienne au moteur occupé -- et request_stop() est le
  // DRAPEAU que lève le décodage de ce Stop. Une pompe sans drapeau ne peut
  // rien conclure ; un drapeau sans pompe n'est jamais levé pendant le seul
  // moment où il servirait.
  //
  // APPELANT DE PRODUCTION (tâche 9 bis) : la branche `Stop` de
  // `RendererCore::run()` -- voir web/renderer/renderer.cpp -- qui l'appelle
  // dès qu'un `Stop` sort de `inbox_`.
  void request_stop() { stopped_ = true; }

  // LE DRAPEAU, LU PAR LES BOUCLES LONGUES. Premier appelant de production :
  // `PlainTextPage::layout` (tâche 7) -- ce qui a retiré, ici, l'orpheline
  // déclarée que la tâche 6 y avait posée (ruling T6-R2).
  //
  // ⚠️ AU GRAIN DU GLYPHE, PAS DE LA LIGNE. Ce commentaire disait « après
  // chaque ligne logique repliée » : c'était vrai de `layout()` elle-même,
  // et faux du fichier entier depuis le ruling T7-R3, qui a posé le poll
  // DANS `wrap_line` (par glyphe au décodage, par glyphe dans la branche
  // dégénérée) -- et la revue finale du jalon 1 y a ajouté les deux
  // balayages qui n'en avaient aucun (recherche du prochain `\n`, étendue
  // d'un mot), par blocs de 4096. Un lecteur qui n'ouvrait que cet en-tête
  // concluait que le moteur n'est interruptible qu'entre deux lignes de
  // texte, ce que page.hpp et page.cpp existent tous les deux pour
  // démentir.
  //
  // ⚠️ ET CE QUI RESTE VRAI MALGRÉ TOUT : la GRANULARITÉ n'est pas la
  // LATENCE. Deux tronçons dominent encore le pire intervalle et ne cèdent
  // la main nulle part -- la croissance de `rows_` et la construction du
  // vecteur de glyphes d'UNE ligne logique. C'est pourquoi le budget de
  // 100 ms du §14.3 est tenu par une BORNE SUR L'ENTRÉE
  // (`Loader::kMaxFileBytes`, mesurée) et pas seulement par cette couture.
  [[nodiscard]] bool stopped() const { return stopped_; }

  // Pour le moteur, entre deux navigations.
  void reset();

  // Un passage sur combien consulte réellement la source. 256 : assez rare
  // pour ne rien coûter dans une boucle de tokeniseur, assez fréquent pour
  // qu'un « Stop » aboutisse en bien moins que les 100 ms exigées.
  static constexpr size_t kPollInterval = 256;

  size_t polls_for_tests() const { return polls_; }

 private:
  Source src_;
  size_t ops_ = 0;
  size_t polls_ = 0;
  bool stopped_ = false;
};

}  // namespace sshos::web
