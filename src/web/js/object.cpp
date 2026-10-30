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
  Heap::note_write(this);
  props_.erase(props_.begin() + (p - props_.data()));   // ordre d'insertion conservé
  reindex();
  return true;
}

bool Arr::put_index(Heap& h, uint32_t i, Value v) {
  if (i != 0xFFFFFFFFu) {
    if (i < dense_.size()) {
      Heap::note_write(this);
      dense_[i] = v;
      return true;
    }
    if (i == dense_.size()) {
      bool indice_au_dessus = false;
      for (const Property& p : props_) {
        uint32_t k = 0;
        if (parse_array_index(p.key, k) && k >= i) { indice_au_dessus = true; break; }
      }
      if (!indice_au_dessus) {
        if (!room_for_one(h, dense_)) return false;
        Heap::note_write(this);
        dense_.push_back(v);
        if (length_ < i + 1) length_ = i + 1;
        return true;
      }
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
  return true;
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
  length_ = plancher;
  return plancher == n;
}

}  // namespace sshos::web::js
