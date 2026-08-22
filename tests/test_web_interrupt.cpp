#include "web/engine/interrupt.hpp"

#include <chrono>
#include <cstddef>

#include "harness.hpp"

using namespace sshos;
using namespace sshos::web;

TEST(web_interrupt_without_a_source_never_stops) {
  // LE DÉFAUT SÛR : un appelant qui oublie la source obtient le comportement
  // d'avant cette classe, jamais un moteur qui s'arrête tout seul.
  Interrupt interrupt;
  for (size_t i = 0; i < Interrupt::kPollInterval * 8; ++i) interrupt.poll();
  CHECK(!interrupt.stopped());
  // Aucune source : rien n'est jamais consulté non plus.
  CHECK_EQ(interrupt.polls_for_tests(), static_cast<size_t>(0));
}

TEST(web_interrupt_consults_its_source_once_per_interval) {
  // LE CORPS CHAUD NE PAIE PAS : 1024 poll() ne doivent consulter la source
  // que 4 fois (1024 / kPollInterval), jamais 1024 fois.
  Interrupt interrupt([] { return false; });
  for (size_t i = 0; i < 1024; ++i) interrupt.poll();
  CHECK_EQ(interrupt.polls_for_tests(), static_cast<size_t>(4));
  CHECK(!interrupt.stopped());
}

TEST(web_interrupt_stays_stopped_once_stopped) {
  // La source rend vrai au tout PREMIER appel, puis faux pour toujours.
  // Ceci distingue « stopped_ = src_(); » (bogue : redeviendrait faux au
  // prochain passage) de « if (src_()) stopped_ = true; » (correct : ne
  // redescend jamais une fois levé).
  bool premier = true;
  Interrupt interrupt([&premier] {
    if (premier) {
      premier = false;
      return true;
    }
    return false;
  });

  for (size_t i = 0; i < Interrupt::kPollInterval; ++i) interrupt.poll();
  CHECK(interrupt.stopped());

  for (size_t i = 0; i < Interrupt::kPollInterval * 5; ++i) interrupt.poll();
  CHECK(interrupt.stopped());
}

TEST(web_interrupt_request_stop_needs_no_source) {
  // Le drapeau et la pompe sont indépendants : request_stop() marche sur une
  // Interrupt SANS source -- c'est ce que la branche Stop du moteur, qui n'a
  // rien à pomper elle-même, doit pouvoir utiliser.
  Interrupt interrupt;
  CHECK(!interrupt.stopped());
  interrupt.request_stop();
  CHECK(interrupt.stopped());

  // poll() sans source reste inoffensif même une fois l'arrêt levé.
  for (size_t i = 0; i < Interrupt::kPollInterval * 2; ++i) interrupt.poll();
  CHECK(interrupt.stopped());
}

TEST(web_interrupt_stops_a_ten_second_loop_in_far_less_than_a_hundred_ms) {
  // LE CRITÈRE DU §14.3, MESURÉ. La source est déjà vraie dès le tout
  // premier passage consulté : c'est le PIRE cas de latence, celui où
  // kPollInterval itérations du corps de boucle s'exécutent avant même que
  // l'arrêt ne soit regardé une seule fois.
  Interrupt interrupt([] { return true; });

  // Boucle SYNTHÉTIQUE : chaque itération coûte un travail simulé fixe, et
  // kIterationsIfUninterrupted est calibré pour valoir environ 10 s si rien
  // ne l'interrompt -- exactement le scénario du §14.3 (un tokeniseur qui
  // tournerait 10 s sans cette couture). kPerIterationCost est délibérément
  // PETIT (10 us) : le nombre d'itérations réellement exécutées avant
  // l'arrêt est borné par kPollInterval (voir plus bas), donc le coût RÉEL
  // de ce cas ne dépend que de kPollInterval * kPerIterationCost, jamais des
  // kIterationsIfUninterrupted, qui ne servent qu'à documenter le scénario
  // que cette classe existe pour rendre interrompable.
  constexpr size_t kIterationsIfUninterrupted = 1'000'000;  // * 10 us = 10 s
  constexpr auto kPerIterationCost = std::chrono::microseconds(10);

  size_t iterations = 0;
  const auto t0 = std::chrono::steady_clock::now();
  for (size_t i = 0; i < kIterationsIfUninterrupted; ++i) {
    interrupt.poll();
    if (interrupt.stopped()) break;
    ++iterations;
    // Travail simulé : occupe le CPU un temps fixe (attente active) plutôt
    // que de dormir -- la granularité réelle d'un sleep_for aussi court
    // n'est pas garantie sous Linux et fausserait la mesure.
    const auto fin = std::chrono::steady_clock::now() + kPerIterationCost;
    while (std::chrono::steady_clock::now() < fin) {
    }
  }
  const auto elapsed_ms =
      std::chrono::duration<double, std::milli>(
          std::chrono::steady_clock::now() - t0)
          .count();

  // L'ASSERTION QUI DISCRIMINE, DÉTERMINISTE : le nombre d'itérations
  // exécutées avant l'arrêt ne dépend d'AUCUNE horloge, seulement du
  // compteur interne d'Interrupt. Le premier appel à poll() qui atteint
  // kPollInterval consulte la source, la trouve déjà vraie, et arme l'arrêt
  // -- donc au plus kPollInterval - 1 corps de boucle ont pu s'exécuter
  // avant que la boucle ne le voie et sorte.
  CHECK_EQ(iterations, Interrupt::kPollInterval - 1);

  // Le chrono reste, MARGE GÉNÉREUSE (100 ms exigés, boucle réglée pour 10 s
  // si non interrompue) : c'est une preuve de corroboration, jamais la
  // preuve elle-même -- celle-ci est l'assertion déterministe ci-dessus. Ce
  // qui ferait flaker CE test précis : une machine si chargée que le
  // planificateur retarde ce processus de plus de ~97 ms cumulés sur les
  // kPollInterval réveils du busy-wait (aucune préemption normale n'atteint
  // cet ordre de grandeur ; seule une machine saturée au point de faire
  // attendre un processus RUNNABLE des dizaines de ms le pourrait -- voir le
  // fil n°1 du 19 août dans REPRISE.md).
  CHECK(elapsed_ms < 100.0);
}

TEST(web_interrupt_reset_clears_the_stopped_flag) {
  // AJOUTÉ, ABSENT DE LA TABLE DE LA BRIEF : aucun des cas nommés par la
  // tâche ne vérifie que reset() lève bien un arrêt déjà armé -- seul le
  // compteur d'opérations y est épinglé. Or c'est la RAISON D'ÊTRE de
  // reset() ("pour le moteur, entre deux navigations", en-tête de la
  // classe) : sans ce comportement, la SECONDE navigation d'une fenêtre
  // resterait arrêtée pour toujours dès la première, avec ou sans Stop.
  Interrupt interrupt([] { return true; });
  for (size_t i = 0; i < Interrupt::kPollInterval; ++i) interrupt.poll();
  CHECK(interrupt.stopped());

  interrupt.reset();
  CHECK(!interrupt.stopped());
}

TEST(web_interrupt_reset_clears_the_operation_counter) {
  // SANS CE COMPORTEMENT : la première navigation après un arrêt hériterait
  // d'un compteur interne à 255 et consulterait la source dès le premier
  // poll() suivant, au lieu d'attendre à nouveau un plein kPollInterval.
  Interrupt interrupt([] { return false; });

  for (size_t i = 0; i < Interrupt::kPollInterval - 1; ++i) interrupt.poll();
  CHECK_EQ(interrupt.polls_for_tests(), static_cast<size_t>(0));

  interrupt.reset();

  // Si reset() ne remettait pas le compteur d'opérations à zéro, ce second
  // passage de kPollInterval - 1 appels ferait déjà dépasser kPollInterval
  // au total (255 + 255 > 256) et déclencherait une consultation ici.
  for (size_t i = 0; i < Interrupt::kPollInterval - 1; ++i) interrupt.poll();
  CHECK_EQ(interrupt.polls_for_tests(), static_cast<size_t>(0));
}
