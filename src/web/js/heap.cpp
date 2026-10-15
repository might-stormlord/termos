// src/web/js/heap.cpp -- ALLOUER, COMPTER, DÉTRUIRE (la collecte : tâche 3).
#include "web/js/heap.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <new>

namespace sshos::web::js {

namespace {
// La TOMBE de la table d'internement (entrées purgées à la tâche 3) : un
// pointeur sentinelle, JAMAIS nullptr, pour ne pas casser les chaînes de
// sondage. Fonction et non variable globale : aucun constructeur global.
Str* tombe() { return reinterpret_cast<Str*>(static_cast<uintptr_t>(1)); }
}  // namespace

Heap::Heap(size_t dur) : hard_(dur) {
  if (soft_ > hard_) soft_ = hard_;
}

Heap::~Heap() {
  Cell* c = toutes_;
  while (c != nullptr) {
    Cell* suivante = c->next_;
    detruire(c);
    c = suivante;
  }
  toutes_ = nullptr;
  // Toutes les cellules sont rendues : il ne reste que la table d'internement
  // elle-même. Toute autre valeur est une asymétrie charge/décharge.
  assert(live_ == interned_.capacity() * sizeof(Str*));
}

bool Heap::charge(size_t octets) {
  if (live_ >= hard_ || octets > hard_ - live_) return false;   // refuse aussi au-dessus du plafond (pas d'enroulement)
  live_ += octets;
  return true;
}

void Heap::decharge(size_t octets) {
  assert(octets <= live_);   // une asymétrie doit CRASHER en Debug, jamais s'absorber
  live_ -= octets;
}

void* Heap::allouer(size_t octets) {
  if (live_ >= hard_ || octets > hard_ - live_) return nullptr;
  void* p = ::operator new(octets);
  live_ += octets;
  return p;
}

void Heap::enfiler(Cell* c, size_t octets) {
  c->bytes_ = static_cast<uint32_t>(octets);
  c->next_ = toutes_;
  toutes_ = c;
  ++cells_;
}

// LA DESTRUCTION EXACTE.
void Heap::detruire(Cell* c) {
  size_t octets = c->bytes_;
  // ⚠️ SWITCH EXHAUSTIF, -Wswitch -Werror : une forme de cellule neuve sans sa
  // branche NE COMPILE PAS. `delete static_cast<Obj*>(c)` sur un Arr serait de
  // l'UB (destructeur non virtuel) -- c'est pour ça qu'il n'y a pas de
  // `default:`.
  switch (c->cell_kind()) {
    case CellKind::Str:
      // Bloc unique : en-tête + unités. Destructeur trivial, puis le bloc.
      static_cast<Str*>(c)->~Str();
      ::operator delete(static_cast<void*>(c));
      break;
    case CellKind::Env: delete static_cast<Env*>(c); break;
    case CellKind::Obj: {
      PlainObj* o = static_cast<PlainObj*>(c);
      // Les vecteurs derrière l'objet ont été CHARGÉS à leur capacité : ils se déchargent ici.
      octets += o->props_.capacity() * sizeof(Property) + o->index_.capacity() * sizeof(uint32_t);
      delete o;
      break;
    }
    case CellKind::Arr: {
      Arr* a = static_cast<Arr*>(c);
      octets += a->props_.capacity() * sizeof(Property) + a->index_.capacity() * sizeof(uint32_t) +
                a->dense_.capacity() * sizeof(Value);
      delete a;
      break;
    }
  }
  assert(octets <= live_);   // idem : la décharge d'une cellule égale ce qu'elle a chargé
  live_ -= octets;
  --cells_;
}

Str* Heap::new_string(std::u16string_view s) {
  if (s.size() > Str::kMaxLength) return nullptr;
  const size_t octets = sizeof(Str) + s.size() * sizeof(char16_t);
  void* mem = allouer(octets);
  if (mem == nullptr) return nullptr;
  Str* r = new (mem) Str(static_cast<uint32_t>(s.size()), hash_units(s));
  if (!s.empty())
    std::memcpy(static_cast<void*>(const_cast<char16_t*>(r->units())), s.data(), s.size() * sizeof(char16_t));
  enfiler(r, octets);
  return r;
}

Str* Heap::intern(std::u16string_view s) {
  const uint32_t h = hash_units(s);
  if (!interned_.empty()) {
    const size_t mask = interned_.size() - 1;
    for (size_t i = h & mask; interned_[i] != nullptr; i = (i + 1) & mask) {
      Str* e = interned_[i];
      if (e != tombe() && e->hash() == h && e->view() == s) return e;
    }
  }
  // Absent. Croissance (facteur de charge <= 0,5) EN CHARGEANT, avant d'allouer le nom.
  if ((interned_count_ + 1) * 2 > interned_.size()) {
    const size_t taille = interned_.empty() ? 64 : interned_.size() * 2;
    if (!charge(taille * sizeof(Str*))) return nullptr;
    std::vector<Str*> neuve(taille, nullptr);
    for (Str* e : interned_) {
      if (e == nullptr || e == tombe()) continue;
      size_t i = e->hash() & (taille - 1);
      while (neuve[i] != nullptr) i = (i + 1) & (taille - 1);
      neuve[i] = e;
    }
    decharge(interned_.capacity() * sizeof(Str*));
    interned_.swap(neuve);
  }
  Str* r = new_string(s);
  if (r == nullptr) return nullptr;
  r->interned_ = true;
  const size_t mask = interned_.size() - 1;
  size_t i = h & mask;
  while (interned_[i] != nullptr && interned_[i] != tombe()) i = (i + 1) & mask;
  interned_[i] = r;
  ++interned_count_;
  return r;
}

PlainObj* Heap::new_object(Obj* prototype) {
  void* mem = allouer(sizeof(PlainObj));
  if (mem == nullptr) return nullptr;
  PlainObj* o = new (mem) PlainObj(prototype);
  enfiler(o, sizeof(PlainObj));
  return o;
}

Arr* Heap::new_array(Obj* prototype) {
  void* mem = allouer(sizeof(Arr));
  if (mem == nullptr) return nullptr;
  Arr* a = new (mem) Arr(prototype);
  enfiler(a, sizeof(Arr));
  return a;
}

Env* Heap::new_env(EnvKind k, Obj* objet, Env* parent) {
  if (objet == nullptr) {
    objet = new_object(nullptr);   // Declarative : PROTOTYPE NUL (§5.4)
    if (objet == nullptr) return nullptr;
  }
  void* mem = allouer(sizeof(Env));
  if (mem == nullptr) return nullptr;
  Env* e = new (mem) Env(k, objet, parent);
  enfiler(e, sizeof(Env));
  return e;
}

}  // namespace sshos::web::js
