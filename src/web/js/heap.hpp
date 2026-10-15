// src/web/js/heap.hpp -- tâche 2 : ALLOUER, COMPTER, DÉTRUIRE. La collecte
// (Tracer, RootSource, WeakHolder, collect_garbage, collect_when_idle, le
// mode torture) arrive à la tâche 3 et s'AJOUTE à cette classe.
#pragma once
#include <cstddef>
#include <string_view>
#include <vector>
#include "web/js/object.hpp"
#include "web/js/string.hpp"

namespace sshos::web::js {

// ⚠️ ORPHELINE DÉCLARÉE (new_*, intern, charge, decharge, pressure) : leurs
// appelants de production sont le compilateur (tâche 6) et la machine
// (tâche 7) ; retirer cette mention à l'arrivée de chacun.
class Heap {
 public:
  // ⚠️ NON MESURÉES (§16.1). kHardBytes est le PLAFOND ; au-delà, les
  // fabriques rendent nullptr et l'appelant DOIT le propager.
  static constexpr size_t kSoftBytes = 32u * 1024u * 1024u;
  static constexpr size_t kHardBytes = 64u * 1024u * 1024u;

  explicit Heap(size_t dur = kHardBytes);
  ~Heap();                       // détruit TOUT, type exact
  Heap(const Heap&) = delete;
  Heap& operator=(const Heap&) = delete;

  [[nodiscard]] Str* new_string(std::u16string_view s);   // CONTENU, jamais interné
  [[nodiscard]] Str* intern(std::u16string_view s);       // NOMS (littéraux du bytecode)
  [[nodiscard]] PlainObj* new_object(Obj* prototype);
  [[nodiscard]] Arr* new_array(Obj* prototype);
  // `objet` : pour Declarative, nullptr => le tas crée un PlainObj À PROTOTYPE NUL.
  [[nodiscard]] Env* new_env(EnvKind k, Obj* objet, Env* parent);

  // ⚠️ LA COMPTABILITÉ N'EST PAS SEULEMENT CELLE DES CELLULES : les vecteurs
  // derrière Obj (props_, index_) et Arr (dense_) vivent HORS des cellules et
  // échapperaient au plafond -- puis RLIMIT_AS tuerait LE MOTEUR. Tout ce qui
  // grossit charge ici, et décharge en rétrécissant ou à la destruction.
  [[nodiscard]] bool charge(size_t octets);
  void decharge(size_t octets);
  // Compte d'office ce qui est DÉJÀ tenu (excédent de capacité d'un vecteur) :
  // jamais sous-compté. live_ peut alors dépasser hard_, d'au plus le surplus
  // d'UN reserve ; dans cet état charge() et allouer() CONTINUENT de refuser
  // (ils testent live_ >= hard_ avant toute soustraction non signée).
  void charge_forced(size_t octets) { live_ += octets; }

  // VRAI dès que kSoftBytes est franchi. Lu par la boucle de la machine
  // (tâche 7), JAMAIS par une fabrique : une fabrique ne collecte jamais.
  [[nodiscard]] bool pressure() const { return live_ >= soft_; }

  [[nodiscard]] size_t live_bytes_for_tests() const { return live_; }
  [[nodiscard]] size_t cells_for_tests() const { return cells_; }
  // LE NOMBRE DE NOMS, PAS la taille de la table (qui compte aussi les cases
  // vides et les tombes).
  [[nodiscard]] size_t interned_for_tests() const { return interned_count_; }

 private:
  void* allouer(size_t octets);          // nullptr au plafond
  void enfiler(Cell* c, size_t octets);  // pose bytes_/next_, compte
  void detruire(Cell* c);                // switch EXHAUSTIF sur cell_kind()

  Cell* toutes_ = nullptr;
  size_t live_ = 0, soft_ = kSoftBytes, hard_;
  size_t cells_ = 0;
  // LA TABLE D'INTERNEMENT. Faible à partir de la tâche 3 (purgée au balayage).
  std::vector<Str*> interned_;          // hachage ouvert sur Str::hash()
  size_t interned_count_ = 0;
};

}  // namespace sshos::web::js
