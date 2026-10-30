// src/web/js/heap.cpp -- ALLOUER, COMPTER, DÉTRUIRE (la collecte : tâche 3).
#include "web/js/heap.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <new>
#include <utility>

namespace sshos::web::js {

namespace {
// La TOMBE de la table d'internement (entrées purgées à la tâche 3) : un
// pointeur sentinelle, JAMAIS nullptr, pour ne pas casser les chaînes de
// sondage. Fonction et non variable globale : aucun constructeur global.
Str* tombe() { return reinterpret_cast<Str*>(static_cast<uintptr_t>(1)); }

// CE QUE LES VECTEURS D'UN CHUNK TIENNENT HORS DE LA CELLULE, à leur capacité.
size_t octets_hors_cellule(const Chunk& c) {
  size_t n = c.code.capacity() * sizeof(uint8_t) + c.constantes.capacity() * sizeof(Value) +
             c.gabarits.capacity() * sizeof(FunctionTemplate) +
             (c.lignes.capacity() + c.noms_appeles.capacity()) * sizeof(std::pair<uint32_t, uint32_t>) +
             c.motifs.capacity() * sizeof(std::unique_ptr<RegexProgram>);
  for (const FunctionTemplate& g : c.gabarits)
    n += (g.parametres.capacity() + g.vars.capacity()) * sizeof(Str*) +
         g.fonctions.capacity() * sizeof(uint32_t);
  for (const std::unique_ptr<RegexProgram>& m : c.motifs) n += m->octets();   // immuables : stables
  return n;
}
}  // namespace

bool is_marked(const Cell* c) { return c != nullptr && c->marked_; }

void Tracer::trace(Cell* c) {
  if (c == nullptr || c->marked_) return;
  c->marked_ = true;            // MARQUER À L'EMPILAGE : une cellule n'entre qu'une fois
  gris_.push_back(c);
}

Heap::Heap(size_t dur) : hard_(dur) {
  if (soft_ > hard_) soft_ = hard_;
  seuil_ = soft_;
}

// LA POLITIQUE DU SEUIL, posée après chaque collecte d'après L, les octets
// vivants qu'elle a laissés :
//
//     seuil = max(soft, min(2 L, L + (hard - L) / 2))
//
//  - 2 L : la croissance géométrique classique. Une collecte coûte O(L) ; la
//    suivante n'a lieu qu'après au moins min(L, (hard - L) / 2) octets
//    alloués, donc le coût de collecte par octet alloué est constant tant
//    que le tas n'est pas près du plafond -- et une boucle qui N'ALLOUE PAS
//    ne collecte plus du tout, quelle que soit la taille des vivants.
//  - L + (hard - L) / 2 : le seuil reste STRICTEMENT sous le plafond (à mi-
//    chemin de la marge restante), pour qu'une collecte ait encore sa chance
//    avant que les fabriques ne refusent. Près du plafond, l'intervalle
//    rétrécit et les collectes se rapprochent : c'est le prix d'un tas
//    presque plein de VIVANTS, et l'issue reste Abort(Heap) au refus.
//  - soft : le plancher. ⚠️ Il ne rend le comportement d'origine (seuil
//    fixe à soft) que pour L <= soft / 2 : alors 2 L <= soft et le seuil
//    vaut soft exactement. Pour soft / 2 < L < soft, 2 L et la mi-marge
//    peuvent dépasser soft (soft = 32 Mio, hard = 64 Mio, L = 20 Mio :
//    seuil = 40 Mio) -- la collecte suivante vient PLUS TARD qu'avec le seuil
//    fixe, jamais plus tôt.
//
// ⚠️ CE QUE LE SEUIL NE PEUT PAS FAIRE SEUL (revue finale, N1) : L est
// mesuré pendant que les temporaires de pile vivent encore. Le seuil peut
// donc s'asseoir près du plafond, et une instruction qui alloue gros
// atteindre le plafond AVANT tout point de sûreté, alors que le tas est
// plein de déchets. C'est la machine qui rattrape ce cas : un refus avant
// tout effet visible rembobine l'instruction, le refus a posé refus_, et le
// point de sûreté collecte avant de la réexécuter (Vm::refus_du_tas(), §9.2).
//
// L >= hard (possible par charge_forced) : seuil = hard, la pression reste
// vraie et les fabriques refusent -- jamais de soustraction non signée.
void Heap::rearmer() {
  refus_ = false;
  const size_t L = live_;
  if (L >= hard_) {
    seuil_ = hard_;
    return;
  }
  const size_t mi_marge = L + (hard_ - L) / 2;
  const size_t double_ = L > hard_ / 2 ? hard_ : 2 * L;   // pas d'enroulement
  seuil_ = std::max(soft_, std::min(double_, mi_marge));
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
  if (live_ >= hard_ || octets > hard_ - live_) {   // refuse aussi au-dessus du plafond (pas d'enroulement)
    refus_ = true;
    return false;
  }
  live_ += octets;
  return true;
}

void Heap::decharge(size_t octets) {
  assert(octets <= live_);   // une asymétrie doit CRASHER en Debug, jamais s'absorber
  live_ -= octets;
}

void* Heap::allouer(size_t octets) {
  if (live_ >= hard_ || octets > hard_ - live_) {
    refus_ = true;
    return nullptr;
  }
  void* p = ::operator new(octets);
  live_ += octets;
  return p;
}

void Heap::enfiler(Cell* c, size_t octets) {
  c->bytes_ = static_cast<uint32_t>(octets);
  c->next_ = toutes_;
  toutes_ = c;
  ++cells_;
#ifndef NDEBUG
  c->serie_ = serie_courante_++;   // >= serie_debut_ : née dans l'instruction en cours
#endif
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
    case CellKind::Fun: {
      Fun* f = static_cast<Fun*>(c);
      octets += f->props_.capacity() * sizeof(Property) + f->index_.capacity() * sizeof(uint32_t) +
                f->args_lies_.capacity() * sizeof(Value);
      delete f;
      break;
    }
    case CellKind::Args: {
      Args* a = static_cast<Args*>(c);
      octets += a->props_.capacity() * sizeof(Property) + a->index_.capacity() * sizeof(uint32_t) +
                a->mapped_.capacity() * sizeof(Str*);
      delete a;
      break;
    }
    case CellKind::Box: {
      Box* b = static_cast<Box*>(c);
      octets += b->props_.capacity() * sizeof(Property) + b->index_.capacity() * sizeof(uint32_t);
      delete b;
      break;
    }
    case CellKind::Regex: {
      Regex* r = static_cast<Regex*>(c);
      // Un programme EMPRUNTÉ (littéral) est compté dans la charge de son Chunk ;
      // un programme POSSÉDÉ (`new RegExp`) a été chargé avec la cellule.
      octets += r->props_.capacity() * sizeof(Property) + r->index_.capacity() * sizeof(uint32_t) +
                (r->propre_ ? r->propre_->octets() : 0);
      delete r;
      break;
    }
    case CellKind::Chunk: {
      Chunk* k = static_cast<Chunk*>(c);
      // Le montant RETENU au scellement, pas les capacités du moment : c'est
      // lui, et lui seul, qui a été chargé (chunk.hpp : immuable après compile()).
      octets += k->charge_;
      delete k;
      break;
    }
  }
  assert(octets <= live_);   // idem : la décharge d'une cellule égale ce qu'elle a chargé
  live_ -= octets;
  --cells_;
}

void Heap::add_root_source(RootSource* s) { racines_.push_back(s); }
void Heap::remove_root_source(RootSource* s) {
  racines_.erase(std::remove(racines_.begin(), racines_.end(), s), racines_.end());
}
void Heap::add_weak_holder(WeakHolder* w) { faibles_.push_back(w); }
void Heap::remove_weak_holder(WeakHolder* w) {
  faibles_.erase(std::remove(faibles_.begin(), faibles_.end(), w), faibles_.end());
}

void Heap::set_limits_for_tests(size_t doux, size_t dur) {
  hard_ = dur;
  soft_ = doux > dur ? dur : doux;
  seuil_ = soft_;
  refus_ = false;   // un refus sous les ANCIENNES bornes ne dit rien des nouvelles
}

// LES ENFANTS D'UNE CELLULE. Jumeau de detruire() : switch EXHAUSTIF, aucune
// forme de cellule neuve ne compile sans sa branche. EMPILE (t.trace), ne récurse pas.
void Heap::tracer_enfants(Tracer& t, Cell* c) {
  switch (c->cell_kind()) {
    case CellKind::Str: break;   // une chaîne n'a pas d'enfants
    case CellKind::Env: {
      Env* e = static_cast<Env*>(c);
      t.trace(e->objet_);
      t.trace(e->parent_);
      break;
    }
    case CellKind::Obj: {
      PlainObj* o = static_cast<PlainObj*>(c);
      t.trace(o->proto_);
      for (const Property& p : o->props_) {
        t.trace(p.key);
        t.trace(p.value);
        t.trace(p.getter);
        t.trace(p.setter);
      }
      break;
    }
    case CellKind::Arr: {
      Arr* a = static_cast<Arr*>(c);
      t.trace(a->proto_);
      for (const Property& p : a->props_) {
        t.trace(p.key);
        t.trace(p.value);
        t.trace(p.getter);
        t.trace(p.setter);
      }
      for (const Value& v : a->dense_) t.trace(v);
      break;
    }
    case CellKind::Fun: {
      // La partie Obj, PUIS ce que la fonction tient en propre : son bytecode,
      // sa chaîne de portée (la fermeture) et le `this` lexical d'une fléchée.
      Fun* f = static_cast<Fun*>(c);
      t.trace(f->proto_);
      for (const Property& p : f->props_) {
        t.trace(p.key);
        t.trace(p.value);
        t.trace(p.getter);
        t.trace(p.setter);
      }
      t.trace(f->chunk_);
      t.trace(f->scope_);
      t.trace(f->this_lexical_);   // ou le `this` LIÉ d'une Bound
      t.trace(f->cible_);          // une Bound : sa cible et ses arguments liés
      for (const Value& v : f->args_lies_) t.trace(v);
      break;
    }
    case CellKind::Args: {
      // La partie Obj, PUIS le maillon des paramètres et leurs NOMS liés : un
      // `arguments` qui survit à sa trame (rendu, capturé) tient seul les deux.
      Args* a = static_cast<Args*>(c);
      t.trace(a->proto_);
      for (const Property& p : a->props_) {
        t.trace(p.key);
        t.trace(p.value);
        t.trace(p.getter);
        t.trace(p.setter);
      }
      t.trace(a->env_);
      for (Str* nom : a->mapped_) t.trace(nom);
      break;
    }
    case CellKind::Box: {
      // La partie Obj, PUIS la valeur primitive : une Box String tient seule
      // sa chaîne (l'enveloppe de `with ('a' + i)` n'a pas d'autre racine).
      Box* b = static_cast<Box*>(c);
      t.trace(b->proto_);
      for (const Property& p : b->props_) {
        t.trace(p.key);
        t.trace(p.value);
        t.trace(p.getter);
        t.trace(p.setter);
      }
      t.trace(b->prim_);
      break;
    }
    case CellKind::Regex: {
      // La partie Obj, PUIS le Chunk qui PORTE le programme d'un littéral
      // (décision n° 3) : sans lui, un littéral rendu par une fonction lirait le
      // programme d'un Chunk collecté. nullptr pour un programme possédé.
      Regex* r = static_cast<Regex*>(c);
      t.trace(r->proto_);
      for (const Property& p : r->props_) {
        t.trace(p.key);
        t.trace(p.value);
        t.trace(p.getter);
        t.trace(p.setter);
      }
      t.trace(r->porteur_);
      break;
    }
    case CellKind::Chunk: {
      // Les constantes ET les noms des gabarits : un nom de paramètre ou de
      // `var` n'est tenu QUE par son gabarit (aucun opcode ne le cite).
      Chunk* k = static_cast<Chunk*>(c);
      for (const Value& v : k->constantes) t.trace(v);
      for (const FunctionTemplate& g : k->gabarits) {
        t.trace(g.nom);
        for (Str* p : g.parametres) t.trace(p);
        for (Str* v : g.vars) t.trace(v);
      }
      break;
    }
  }
}

// LA TABLE D'INTERNEMENT EST UNE TABLE FAIBLE : un nom que plus rien ne tient
// devient une TOMBE (jamais nullptr : ce serait casser les chaînes de sondage).
// ⚠️ PUIS la table est RÉINDEXÉE SUR PLACE, sans tombe : la croissance de
// intern() ne compte que les noms vivants ; des tombes accumulées de collecte en
// collecte rempliraient la table et la sonde (qui s'arrête sur nullptr) ne
// terminerait jamais. La capacité ne change pas : la comptabilité reste symétrique.
void Heap::purger_interned() {
  std::vector<Str*> vivants;   // TEMPORAIRE de la collecte, non chargé (comme gris_)
  vivants.reserve(interned_count_);
  for (Str*& e : interned_) {
    if (e == nullptr || e == tombe()) continue;
    if (e->marked_) vivants.push_back(e);
    else { e = tombe(); --interned_count_; }
  }
  std::fill(interned_.begin(), interned_.end(), nullptr);
  if (interned_.empty()) return;
  const size_t mask = interned_.size() - 1;
  for (Str* e : vivants) {
    size_t i = e->hash() & mask;
    while (interned_[i] != nullptr) i = (i + 1) & mask;
    interned_[i] = e;
  }
}

void Heap::collect_garbage() {
  ++collections_;
  Tracer t;
  // PHASE 1 -- les sources, dans l'ordre d'enregistrement, puis la fermeture.
  for (RootSource* s : racines_) s->trace_roots(t);
  while (!t.gris_.empty()) {
    Cell* c = t.gris_.back();
    t.gris_.pop_back();
    tracer_enfants(t, c);       // ⚠️ EMPILE, NE RÉCURSE PAS
  }
  // PHASE 2 -- les tables faibles : APRÈS le marquage, AVANT le balayage.
  purger_interned();
  for (WeakHolder* w : faibles_) w->drop_unmarked();
  // PHASE 3 -- le balayage : détruire le non-marqué, démarquer le reste.
  Cell** lien = &toutes_;
  while (Cell* c = *lien) {
    if (!c->marked_) { *lien = c->next_; detruire(c); }
    else { c->marked_ = false; lien = &c->next_; }
  }
  rearmer();   // ⚠️ SANS LUI, la machine collecte à CHAQUE instruction dès que L > soft
}

bool Heap::collect_when_idle() {
  if (en_execution_ != 0) return false;
  collect_garbage();
  return true;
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

Fun* Heap::new_function(Obj* prototype, Chunk* c, uint32_t gabarit, Env* portee, Value this_lexical) {
  void* mem = allouer(sizeof(Fun));
  if (mem == nullptr) return nullptr;
  Fun* f = new (mem) Fun(prototype, c, gabarit, portee, this_lexical);
  enfiler(f, sizeof(Fun));
  return f;
}

Fun* Heap::new_intrinsic(Obj* prototype, IntrinsicId id) {
  void* mem = allouer(sizeof(Fun));
  if (mem == nullptr) return nullptr;
  Fun* f = new (mem) Fun(prototype, id);
  enfiler(f, sizeof(Fun));
  return f;
}

Fun* Heap::new_native(Obj* prototype, NativeId id) {
  void* mem = allouer(sizeof(Fun));
  if (mem == nullptr) return nullptr;
  Fun* f = new (mem) Fun(prototype, static_cast<uint16_t>(id));
  enfiler(f, sizeof(Fun));
  return f;
}

Fun* Heap::new_bound(Obj* prototype, Fun* cible, Value this_lie, const Value* argv, size_t argc) {
  assert(cible != nullptr && cible->form() != FunForm::Bound && "bind aplatit : jamais une liée de liée");
  // Le vecteur est chargé AVANT la cellule : un échec ne laisse rien à défaire.
  if (!charge(argc * sizeof(Value))) return nullptr;
  void* mem = allouer(sizeof(Fun));
  if (mem == nullptr) {
    decharge(argc * sizeof(Value));
    return nullptr;
  }
  Fun* f = new (mem) Fun(prototype, cible, this_lie);
  f->args_lies_.reserve(argc);
  if (f->args_lies_.capacity() > argc) charge_forced((f->args_lies_.capacity() - argc) * sizeof(Value));
  f->args_lies_.assign(argv, argv + argc);
  enfiler(f, sizeof(Fun));
  return f;
}

Box* Heap::new_box(Obj* prototype, Value primitive, BoxClass k) {
  void* mem = allouer(sizeof(Box));
  if (mem == nullptr) return nullptr;
  Box* b = new (mem) Box(prototype, primitive, k);
  enfiler(b, sizeof(Box));
  return b;
}

Regex* Heap::new_regex(Obj* prototype, std::unique_ptr<RegexProgram> programme) {
  void* mem = allouer(sizeof(Regex));
  if (mem == nullptr) return nullptr;   // `programme` est libéré à la sortie
  const RegexProgram* p = programme.get();
  Regex* r = new (mem) Regex(prototype, p, nullptr, std::move(programme));
  if (!charge(p->octets())) {
    // Rien n'est enfilé : la cellule n'a jamais existé pour le tas (comme new_chunk).
    delete r;   // libère aussi le programme
    live_ -= sizeof(Regex);
    return nullptr;
  }
  enfiler(r, sizeof(Regex));
  return r;
}

Regex* Heap::new_regex_literal(Obj* prototype, Chunk* porteur, uint32_t indice) {
  assert(porteur != nullptr && indice < porteur->motifs.size());
  void* mem = allouer(sizeof(Regex));
  if (mem == nullptr) return nullptr;
  Regex* r = new (mem) Regex(prototype, porteur->motifs[indice].get(), porteur, nullptr);
  enfiler(r, sizeof(Regex));
  return r;
}

Args* Heap::new_arguments(Obj* prototype, Env* env, const std::vector<Str*>& mapped) {
  // Le vecteur est chargé AVANT la cellule : un échec ne laisse rien à défaire.
  if (!charge(mapped.size() * sizeof(Str*))) return nullptr;
  void* mem = allouer(sizeof(Args));
  if (mem == nullptr) {
    decharge(mapped.size() * sizeof(Str*));
    return nullptr;
  }
  Args* a = new (mem) Args(prototype, env);
  a->mapped_.reserve(mapped.size());
  // Capacité obtenue > demandée : l'excédent est compté d'office (jamais
  // sous-compté ; la décharge de detruire() vaut capacity()).
  if (a->mapped_.capacity() > mapped.size()) charge_forced((a->mapped_.capacity() - mapped.size()) * sizeof(Str*));
  a->mapped_.assign(mapped.begin(), mapped.end());
  enfiler(a, sizeof(Args));
  return a;
}

Chunk* Heap::new_chunk(std::vector<uint8_t> code, std::vector<Value> constantes,
                       std::vector<FunctionTemplate> gabarits,
                       std::vector<std::pair<uint32_t, uint32_t>> lignes,
                       std::vector<std::pair<uint32_t, uint32_t>> noms_appeles,
                       std::vector<std::unique_ptr<RegexProgram>> motifs) {
  void* mem = allouer(sizeof(Chunk));
  if (mem == nullptr) return nullptr;
  Chunk* k = new (mem) Chunk();
  k->code = std::move(code);
  k->constantes = std::move(constantes);
  k->gabarits = std::move(gabarits);
  k->lignes = std::move(lignes);
  k->noms_appeles = std::move(noms_appeles);
  k->motifs = std::move(motifs);
  const size_t octets = octets_hors_cellule(*k);
  if (!charge(octets)) {
    // Rien n'est enfilé : la cellule n'a jamais existé pour le tas.
    delete k;
    live_ -= sizeof(Chunk);
    return nullptr;
  }
  k->charge_ = octets;
  enfiler(k, sizeof(Chunk));
  return k;
}

}  // namespace sshos::web::js
