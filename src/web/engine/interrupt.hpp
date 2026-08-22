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
  // ORPHELINE DÉCLARÉE, ET TEMPORAIRE (ruling T6-R2) : aucun appelant de
  // production aujourd'hui -- la tâche 6 pose la couture avant que la
  // branche `Stop` du moteur (RendererCore::feed(), tâche 9 bis) n'existe
  // pour la lever. CE PARAGRAPHE DOIT ÊTRE RETIRÉ le jour où cette branche
  // appelle request_stop() : une orpheline déclarée qui survit à son
  // appelant devient un commentaire qui ment, et ce jalon en a déjà réparé
  // deux.
  void request_stop() { stopped_ = true; }

  // ORPHELINE DÉCLARÉE, ET TEMPORAIRE (ruling T6-R2) : aucun appelant de
  // production aujourd'hui -- les boucles longues qui doivent la consulter
  // (`Page::layout`, tâche 7 ; `Loader::poll`, tâche 9) n'existent pas
  // encore. CE PARAGRAPHE DOIT ÊTRE RETIRÉ dès que l'une de ces boucles
  // appelle stopped() : une orpheline déclarée qui survit à son appelant
  // devient un commentaire qui ment, et ce jalon en a déjà réparé deux.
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
