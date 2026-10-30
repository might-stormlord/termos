// src/web/js/object.cpp -- propriétés, index de hachage, tableaux.
#include "web/js/object.hpp"

#include <algorithm>
#include <cassert>
#include <string>
#include <utility>

#include "web/js/heap.hpp"

namespace sshos::web::js {

namespace {

// Fait grossir `v` à `voulu` éléments de CAPACITÉ en chargeant le tas AVANT
// d'allouer, puis réconcilie avec la capacité réellement obtenue : la
// décharge à la destruction vaut capacity() * sizeof(T), elle doit tomber juste.
template <class T>
bool reserve_charged(Heap& h, std::vector<T>& v, size_t voulu) {
  if (voulu <= v.capacity()) return true;
  if (!h.charge((voulu - v.capacity()) * sizeof(T))) return false;
  v.reserve(voulu);
  // Capacité obtenue > demandée : l'excédent est COMPTÉ d'office (il est
  // réellement tenu, et la décharge à la destruction vaut capacity()). On ne
  // le refuse pas : un échec ici laisserait une asymmétrie silencieuse ;
  // dépasser le plafond de quelques octets est borné et honnête.
  if (v.capacity() > voulu) h.charge_forced((v.capacity() - voulu) * sizeof(T));
  return true;
}

// Prépare la place pour UN élément de plus (croissance géométrique).
template <class T>
bool room_for_one(Heap& h, std::vector<T>& v) {
  if (v.size() < v.capacity()) return true;
  return reserve_charged(h, v, std::max<size_t>(4, v.capacity() * 2));
}

size_t index_size_for(size_t count) {
  size_t n = 32;
  while (n < count * 2) n *= 2;   // facteur de charge <= 0,5
  return n;
}

void index_insert(std::vector<uint32_t>& index, const Str* key, size_t pos) {
  const size_t mask = index.size() - 1;
  size_t i = key->hash() & mask;
  while (index[i] != 0) i = (i + 1) & mask;
  index[i] = static_cast<uint32_t>(pos + 1);
}

// Un indice de tableau : décimal canonique, < 2^32 - 1 (ES5.1 §15.4).
bool parse_array_index(const Str* k, uint32_t& out) {
  const size_t n = k->length();
  if (n == 0 || n > 10) return false;
  if (n > 1 && k->unit_at(0) == u'0') return false;
  uint64_t v = 0;
  for (size_t i = 0; i < n; ++i) {
    const char16_t c = k->unit_at(i);
    if (c < u'0' || c > u'9') return false;
    v = v * 10 + (c - u'0');
  }
  if (v >= 4294967295ull) return false;
  out = static_cast<uint32_t>(v);
  return true;
}

// LA CLÉ DÉCIMALE de `i` dans `buf` (10 unités suffisent : i < 2^32), sans allouer.
std::u16string_view decimale(uint32_t i, char16_t (&buf)[10]) {
  size_t n = 10;
  do {
    buf[--n] = static_cast<char16_t>(u'0' + i % 10);
    i /= 10;
  } while (i != 0);
  return std::u16string_view(buf + n, 10 - n);
}

}  // namespace

// ICI ET NON DANS value.cpp : c'est le seul endroit où Fun est complet ET
// où la conversion Fun* -> Cell* se voit. Le marqueur lit c_ comme un Cell*.
Value Value::function(Fun* f) {
  assert(f != nullptr);
  Value v;
  v.t_ = Type::Function;
  v.c_ = f;
  return v;
}

const Property* Obj::find_own(const Str* key) const {
  if (index_.empty()) {
    for (const Property& p : props_)
      if (same_text(p.key, key)) return &p;
    return nullptr;
  }
  const size_t mask = index_.size() - 1;
  size_t i = key->hash() & mask;
  while (index_[i] != 0) {
    const Property& p = props_[index_[i] - 1];
    if (same_text(p.key, key)) return &p;
    i = (i + 1) & mask;
  }
  return nullptr;
}

const Property* Obj::find_own_view(std::u16string_view key) const {
  if (index_.empty()) {
    for (const Property& p : props_)
      if (p.key->view() == key) return &p;
    return nullptr;
  }
  const size_t mask = index_.size() - 1;
  size_t i = hash_units(key) & mask;   // le hachage de Str (string.cpp)
  while (index_[i] != 0) {
    const Property& p = props_[index_[i] - 1];
    if (p.key->view() == key) return &p;
    i = (i + 1) & mask;
  }
  return nullptr;
}

Property* Obj::find_own(const Str* key) {
  return const_cast<Property*>(static_cast<const Obj*>(this)->find_own(key));
}

// L'ÉPOQUE DEBUG (R6, heap.hpp) : CHAQUE mutateur la compte, au moment où il
// ÉCRIT -- après tout ce qui peut échouer, jamais à l'entrée : un mutateur qui
// refuse faute de tas n'a rien écrit, et son appelant a le droit de rejouer.
void Obj::prevent_extensions() {
  Heap::note_write(this);
  extensible_ = false;
}

void Args::unmap(size_t i) {
  if (i >= mapped_.size()) return;
  Heap::note_write(this);
  mapped_[i] = nullptr;
}

void Args::unmap_key(const Str* key) {
  uint32_t i = 0;
  if (parse_array_index(key, i)) unmap(i);
}

void Arr::make_length_readonly() {
  Heap::note_write(this);
  length_ecrivable_ = false;
}

void Obj::set_own_attributes(Property* p, uint8_t flags, Value value, Value getter, Value setter) {
  assert(p >= props_.data() && p < props_.data() + props_.size() && "une propriété d'un AUTRE objet");
  Heap::note_write(this);
  p->flags = flags;
  p->value = value;
  p->getter = getter;
  p->setter = setter;
}

void Obj::set_own_value(Property* p, Value v) {
  assert(p >= props_.data() && p < props_.data() + props_.size() && "une propriété d'un AUTRE objet");
  assert(!(p->flags & kAccessor) && "set_own_value sur un accesseur");
  Heap::note_write(this);
  p->value = v;
}

void Fun::mark_bootstrap_constructor() {
  Heap::note_write(this);
  constructeur_amorce_ = true;
}

std::vector<uint32_t> Obj::own_keys_in_order(size_t& nb_indices) const {
  std::vector<std::pair<uint32_t, uint32_t>> indices;   // (indice, position)
  std::vector<uint32_t> r;
  r.reserve(props_.size());
  for (size_t j = 0; j < props_.size(); ++j) {
    uint32_t k = 0;
    if (parse_array_index(props_[j].key, k)) indices.emplace_back(k, static_cast<uint32_t>(j));
  }
  // Deux clés d'indice ne sont jamais égales (find_own avant chaque ajout) :
  // le tri n'a pas besoin d'être stable.
  std::sort(indices.begin(), indices.end());
  for (const auto& [k, j] : indices) r.push_back(j);
  nb_indices = indices.size();
  for (size_t j = 0; j < props_.size(); ++j) {
    uint32_t k = 0;
    if (!parse_array_index(props_[j].key, k)) r.push_back(static_cast<uint32_t>(j));
  }
  return r;
}

void Obj::reindex() {
  if (index_.empty()) return;
  std::fill(index_.begin(), index_.end(), 0u);   // taille inchangée : aucune allocation
  for (size_t i = 0; i < props_.size(); ++i) index_insert(index_, props_[i].key, i);
}

bool Obj::push_property(Heap& h, const Property& p) {
  if (!extensible_) return false;
  return inserer(h, p);
}

bool Obj::reinserer(Heap& h, Str* key, Value v, uint8_t flags) {
  return inserer(h, Property{key, v, Value::undefined(), Value::undefined(),
                             static_cast<uint8_t>(flags & ~kAccessor)});
}

// L'AJOUT LUI-MÊME, sans regarder extensible_ (push_property le regarde,
// reinserer non).
bool Obj::inserer(Heap& h, const Property& p) {
  if (props_.size() >= kMaxOwnProperties) return false;
  if (!room_for_one(h, props_)) return false;
  const size_t apres = props_.size() + 1;
  const bool refaire = apres > kIndexThreshold && index_.size() < index_size_for(apres);
  if (refaire && !reserve_charged(h, index_, index_size_for(apres))) return false;
  Heap::note_write(this);
  props_.push_back(p);
  uint32_t k = 0;
  if (!indices_ && parse_array_index(p.key, k)) indices_ = true;
  if (refaire) {
    index_.assign(index_size_for(apres), 0u);   // dans la capacité réservée
    for (size_t i = 0; i < props_.size(); ++i) index_insert(index_, props_[i].key, i);
  } else if (!index_.empty()) {
    index_insert(index_, p.key, props_.size() - 1);
  }
  return true;
}

bool Obj::add_own(Heap& h, Str* key, Value v, uint8_t flags) {
  return push_property(h, Property{key, v, Value::undefined(), Value::undefined(),
                                   static_cast<uint8_t>(flags & ~kAccessor)});
}

bool Obj::add_accessor(Heap& h, Str* key, Value getter, Value setter, uint8_t flags) {
  return push_property(h, Property{key, Value::undefined(), getter, setter,
                                   static_cast<uint8_t>(flags | kAccessor)});
}

bool Obj::reserve_own(Heap& h, size_t n) {
  const size_t apres = props_.size() + n;
  if (apres > props_.capacity() &&
      !reserve_charged(h, props_, std::max<size_t>({apres, props_.capacity() * 2, 4})))
    return false;
  // L'index tel que push_property() le referait pour `apres` propriétés : il le
  // trouvera déjà à sa capacité (assign() dans la capacité réservée).
  if (apres > kIndexThreshold && !reserve_charged(h, index_, index_size_for(apres))) return false;
  return true;
}

bool Obj::remove_own(const Str* key) {
  const Property* p = find_own(key);
  if (p == nullptr || (p->flags & kConfigurable) == 0) return false;
  uint32_t k = 0;
  const bool indice = parse_array_index(p->key, k);
  Heap::note_write(this);
  props_.erase(props_.begin() + (p - props_.data()));   // ordre d'insertion conservé
  reindex();
  if (indice) recompter_indices();
  return true;
}

// has_index_keys() EXACT (m2, revue de 12b) : recalculé sur props_ après un
// retrait qui a pu ôter la dernière clé d'indice. O(props_) : le même ordre que le
// reindex() ou l'effacement qui le précède.
void Obj::recompter_indices() {
  uint32_t k = 0;
  indices_ = std::any_of(props_.begin(), props_.end(), [&k](const Property& p) { return parse_array_index(p.key, k); });
}

bool Arr::put_index(Heap& h, uint32_t i, Value v) {
  if (i != 0xFFFFFFFFu) {
    if (i < dense_.size()) {
      Heap::note_write(this);
      dense_[i] = v;
      return true;
    }
    if (i == dense_.size()) {
      if (!has_index_keys()) {
        if (!room_for_one(h, dense_)) return false;
        Heap::note_write(this);
        dense_.push_back(v);
        if (length_ < i + 1) length_ = i + 1;
        return true;
      }
      // UNE CLÉ D'INDICE PROPRE EXISTE. La clé i elle-même : sa propriété est
      // écrite (ci-dessous, comme avant 12c). Sinon : l'ajout, et la reprise de
      // la queue (reprendre_la_queue).
      char16_t buf[10];
      if (find_own_view(decimale(i, buf)) == nullptr) return reprendre_la_queue(h, i, &v) == Reprise::Faite;
    }
  }
  // Propriété ordinaire à clé décimale (indice épars, ou 2^32 - 1 qui n'est pas un indice).
  const std::string dec = std::to_string(i);
  const std::u16string wide(dec.begin(), dec.end());
  Str* key = h.new_string(wide);
  if (key == nullptr) return false;
  if (Property* p = find_own(key)) {
    Heap::note_write(this);
    p->value = v;
  } else if (!add_own(h, key, v, kDefaultData)) {   // push_property compte l'époque
    return false;
  }
  if (i != 0xFFFFFFFFu && length_ < i + 1) length_ = i + 1;
  if (i != 0xFFFFFFFFu) crediter_la_reprise(h);   // ronde 4 : une écriture éparse
  return true;
}

// LE CRÉDIT DE REPRISE (ronde 4 ; la borne est au-dessus de reprendre_la_queue).
// Une écriture ÉPARSE -- une clé d'indice propre allouée ou réécrite, par put_index
// ou par l'écriture ordinaire de la machine (Vm::ecrire) -- crédite
// kCreditParEcriture. Assez de crédit pour couvrir props_ : la suite qui part de
// la fin dense est tentée ici. Sans elle, un tableau remué une fois puis rempli par
// `push` (des écritures AU-DELÀ de la fin dense), ou décalé par le `shift`
// générique (des RÉÉCRITURES de clés éparses), ne retrouverait jamais sa partie
// dense. Un refus du tas laisse le tableau épars : l'écriture, elle, est faite.
void Arr::crediter_la_reprise(Heap& h) {
  credit_ = credit_ > 0xFFFFFFFFu - kCreditParEcriture ? 0xFFFFFFFFu : credit_ + kCreditParEcriture;
  if (credit_ >= props_.size() && has_index_keys()) (void)reprendre_la_queue(h, static_cast<uint32_t>(dense_.size()), nullptr);
}

// ⚠️ EXCEPTION NOMMÉE (§9.2 et §15.2 de la spec, revue finale de la phase A) :
// O(longueur de la queue) en UNE instruction, sans point de sûreté interne --
// une clé décimale fabriquée par élément re-clé. Bornée par kMaxOwnProperties
// et par le plafond du tas.
bool Arr::remove_index(Heap& h, uint32_t i) {
  assert(i < dense_.size());
  const size_t queue = dense_.size() - i - 1;
  const size_t apres = props_.size() + queue;
  if (apres > kMaxOwnProperties) return false;   // l'appelant a vérifié : RangeError chez lui
  // TOUT CE QUI PEUT ÉCHOUER, AVANT LA PREMIÈRE COPIE : les clés, puis la
  // place de props_ et de l'index, chargées. Un échec laisse le tableau
  // INTACT (les clés déjà faites sont des déchets que la collecte reprend).
  std::vector<Str*> cles;
  cles.reserve(queue);   // TEMPORAIRE de l'opération, non chargé (comme gris_)
  for (size_t j = i + 1; j < dense_.size(); ++j) {
    const std::string dec = std::to_string(j);
    Str* key = h.new_string(std::u16string(dec.begin(), dec.end()));
    if (key == nullptr) return false;
    cles.push_back(key);
  }
  if (!reserve_charged(h, props_, apres)) return false;
  if (apres > kIndexThreshold && !reserve_charged(h, index_, index_size_for(apres))) return false;
  Heap::note_write(this);   // même pour une queue vide : dense_ rétrécit
  // reinserer et non add_own : un tableau NON EXTENSIBLE se re-clé quand même
  // (la propriété existait déjà, dans la partie dense).
  for (size_t k = 0; k < queue; ++k) {
    const bool ok = reinserer(h, cles[k], dense_[i + 1 + k], kDefaultData);   // dans la place réservée
    assert(ok);
    (void)ok;
  }
  dense_.resize(i);   // rétrécir ne change pas la capacité : la décharge reste juste
  return true;
}

// ⚠️ EXCEPTION NOMMÉE (§9.2 et §15.2 de la spec), sur le patron de
// remove_index : O(size - depuis) en UNE instruction, sans point de sûreté
// interne. Les clés d'abord, puis la place de props_ et de l'index, chargées ;
// un échec laisse le tableau INTACT. Les indices denses sont tous < depuis ou
// copiés ici : props_ ne porte aucune clé d'indice < dense_.size() (put_index
// et remove_index le garantissent), donc aucun doublon.
bool Arr::despecialiser(Heap& h, uint32_t depuis) {
  if (depuis >= dense_.size()) return true;   // rien à faire, rien d'écrit
  const size_t queue = dense_.size() - depuis;
  const size_t apres = props_.size() + queue;
  if (apres > kMaxOwnProperties) return false;
  std::vector<Str*> cles;
  cles.reserve(queue);   // TEMPORAIRE de l'opération, non chargé (comme gris_)
  for (size_t j = depuis; j < dense_.size(); ++j) {
    const std::string dec = std::to_string(j);
    Str* key = h.new_string(std::u16string(dec.begin(), dec.end()));
    if (key == nullptr) return false;
    cles.push_back(key);
  }
  if (!reserve_charged(h, props_, apres)) return false;
  if (apres > kIndexThreshold && !reserve_charged(h, index_, index_size_for(apres))) return false;
  Heap::note_write(this);
  for (size_t k = 0; k < queue; ++k) {
    const bool ok = reinserer(h, cles[k], dense_[depuis + k], kDefaultData);   // dans la place réservée
    assert(ok);
    (void)ok;
  }
  dense_.resize(depuis);   // rétrécir ne change pas la capacité : la décharge reste juste
  return true;
}

bool Arr::set_length(Heap& h, uint32_t n) {
  (void)h;
  Heap::note_write(this);   // n'échoue jamais faute de tas : compté d'entrée
  if (n >= length_) {
    length_ = n;
    return true;
  }
  // ES5.1 §15.4.5.1 : on supprime de haut en bas et on s'ARRÊTE au premier
  // refus. Le plancher est donc (plus haut indice non configurable >= n) + 1 :
  // rien en dessous n'est touché, ni la partie dense ni les indices épars.
  uint32_t plancher = n;
  for (const Property& p : props_) {
    uint32_t k = 0;
    if (parse_array_index(p.key, k) && k >= n && (p.flags & kConfigurable) == 0)
      plancher = std::max(plancher, k + 1);
  }
  if (dense_.size() > plancher) dense_.resize(plancher);   // rétrécir ne change pas la capacité
  for (size_t j = 0; j < props_.size();) {
    uint32_t k = 0;
    if (parse_array_index(props_[j].key, k) && k >= plancher) {
      props_.erase(props_.begin() + static_cast<std::ptrdiff_t>(j));   // configurable : sous le plancher aucun ne l'est
      continue;
    }
    ++j;
  }
  reindex();
  if (has_index_keys()) recompter_indices();   // m2 : la troncature a pu ôter la dernière clé d'indice
  length_ = plancher;
  return plancher == n;
}

bool Arr::splice_dense(Heap& h, uint32_t debut, uint32_t nb, const Value* items, size_t n) {
  assert(dense_.size() == length_ && debut <= dense_.size() && nb <= dense_.size() - debut);
  const size_t apres = dense_.size() - nb + n;
  assert(apres <= 0xFFFFFFFFull && "l'appelant borne la longueur");
  // ALLOUER D'ABORD (croissance géométrique), ÉCRIRE ENSUITE.
  if (apres > dense_.capacity() && !reserve_charged(h, dense_, std::max(apres, dense_.capacity() * 2))) return false;
  Heap::note_write(this);
  const auto d = dense_.begin() + debut;
  if (n < nb) {
    std::copy(items, items + n, d);
    dense_.erase(d + static_cast<std::ptrdiff_t>(n), d + nb);   // rétrécir garde la capacité
  } else {
    std::copy(items, items + nb, d);
    dense_.insert(d + nb, items + nb, items + n);              // dans la capacité réservée
  }
  length_ = static_cast<uint32_t>(apres);
  return true;
}

void Arr::reverse_dense() {
  assert(dense_.size() == length_);
  Heap::note_write(this);
  std::reverse(dense_.begin(), dense_.end());
}

// LA RÉABSORPTION (report de la phase A, registre de la tâche 2 ; tâche 12c,
// rondes 1 à 4). Deux appelants, dans put_index :
// - un AJOUT en queue (i == dense_.size(), la clé i ABSENTE -- put_index l'a
//   cherchée) sur un tableau qui porte des clés d'indice propres : `*v` va dans la
//   partie dense, puis la suite i+1, i+2… peut la rejoindre ;
// - une écriture ÉPARSE (crediter_la_reprise), quand le crédit couvre props_ :
//   `v` est nul, et la suite part de la fin dense elle-même (debut == dense_.size()).
// La suite : des propriétés de DONNÉES ORDINAIRES (kDefaultData) consécutives --
// seulement sur un tableau extensible.
// ⚠️ LE COÛT (I1 de la revue) : chaque clé se cherche par l'index (find_own_view,
// sans allouer), jamais par une passe sur props_. La reprise efface et réindexe
// props_ en O(p) : elle ne se fait que si la suite compte m >= p/4 clés
// (kFractionReprise).
// ⚠️ LE CRÉDIT (ronde 4 ; N1 et la re-revue 3). remove_index et despecialiser
// REMETTENT des cases denses en propriétés : `delete a[k]; a[k] = v` en boucle
// faisait osciller toute la queue (30-40 fois BASE). Le drapeau (ronde 2) figeait
// pour toujours un tableau remué une fois ; le compteur à remise à zéro (ronde 3)
// se remettait à zéro à bas prix (`push` puis `pop`, une clé éparse jetable,
// `a.length = N`). D'où un CRÉDIT, sans aucune remise :
// - chaque écriture éparse (une clé d'indice propre allouée ou réécrite, chacune
//   une opération O(1) du script) ajoute kCreditParEcriture = 4 ; rien d'autre ne
//   crédite -- ni remove_index, ni despecialiser, ni set_length, ni remove_own ;
// - chaque clé TROUVÉE par la mesure consomme une unité, reprise ou non ; la mesure
//   s'arrête quand le crédit est épuisé (au plus une recherche de plus, O(1)).
// LA BORNE : les recherches et les reprises (O(p) <= 4m) coûtent au plus
// O(4 x écritures éparses), qui ont chacune déjà payé leur O(1) à BASE ; et une case n'est remise en propriété (remove_index, despecialiser) qu'après
// être devenue dense par une écriture ou par une reprise payée -- au plus
// écritures + crédit consommé. Total : BASE + O(écritures), quel que soit le motif.
// ⚠️ ALLOUER D'ABORD : la capacité de dense_ AVANT le premier retrait ; Tas
// laisse le tableau INTACT. Les propriétés reprises étaient {W, E, C} : la partie
// dense les porte à l'identique (même valeur, mêmes attributs).
Arr::Reprise Arr::reprendre_la_queue(Heap& h, uint32_t debut, const Value* v) {
  assert(debut == dense_.size() && has_index_keys());
  constexpr size_t kFractionReprise = 4;
  const size_t p = props_.size();
  std::vector<size_t> suite;   // TEMPORAIRE de l'opération, non chargé : les positions des clés reprises
  if (extensible()) {
    char16_t buf[10];
    const uint64_t premier = static_cast<uint64_t>(debut) + (v != nullptr ? 1 : 0);
    for (uint64_t k = premier; suite.size() < credit_ && k < 0xFFFFFFFFull; ++k) {
      const Property* q = find_own_view(decimale(static_cast<uint32_t>(k), buf));
      if (q == nullptr || q->flags != kDefaultData) break;
      suite.push_back(static_cast<size_t>(q - props_.data()));
    }
    credit_ -= static_cast<uint32_t>(suite.size());   // la mesure se paie, reprise ou non
    if (suite.size() * kFractionReprise < p) suite.clear();   // trop courte : rien n'est repris
  }
  const size_t m = suite.size();
  if (v == nullptr && m == 0) return Reprise::Faite;   // rien à écrire
  // ALLOUER D'ABORD : la place de v et des m reprises (croissance géométrique).
  const size_t voulu = dense_.size() + (v != nullptr ? 1 : 0) + m;
  if (voulu > dense_.capacity() && !reserve_charged(h, dense_, std::max({voulu, dense_.capacity() * 2, size_t{4}})))
    return Reprise::Tas;
  std::vector<bool> otee;   // TEMPORAIRE, non chargé
  if (m > 0) {
    otee.assign(p, false);
    for (size_t r : suite) otee[r] = true;
  }
  // ÉCRIRE ENSUITE : plus rien n'alloue (rétrécir props_ garde sa capacité).
  Heap::note_write(this);
  if (v != nullptr) dense_.push_back(*v);
  for (size_t r : suite) dense_.push_back(props_[r].value);
  if (m > 0) {
    size_t w = 0;
    for (size_t j = 0; j < p; ++j)
      if (!otee[j]) props_[w++] = props_[j];   // ordre d'insertion conservé
    props_.resize(w);
    reindex();
    recompter_indices();   // m2 : la reprise a pu ôter la dernière clé d'indice
  }
  if (v != nullptr && length_ < debut + 1) length_ = debut + 1;
  return Reprise::Faite;
}

}  // namespace sshos::web::js
