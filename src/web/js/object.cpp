// src/web/js/object.cpp -- propriétés, index de hachage, tableaux.
#include "web/js/object.hpp"

#include <algorithm>
#include <string>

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
  if (v.capacity() > voulu) (void)h.charge((v.capacity() - voulu) * sizeof(T));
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

void Obj::reindex() {
  if (index_.empty()) return;
  std::fill(index_.begin(), index_.end(), 0u);   // taille inchangée : aucune allocation
  for (size_t i = 0; i < props_.size(); ++i) index_insert(index_, props_[i].key, i);
}

bool Obj::push_property(Heap& h, const Property& p) {
  if (!extensible_ || props_.size() >= kMaxOwnProperties) return false;
  if (!room_for_one(h, props_)) return false;
  const size_t apres = props_.size() + 1;
  const bool refaire = apres > kIndexThreshold && index_.size() < index_size_for(apres);
  if (refaire && !reserve_charged(h, index_, index_size_for(apres))) return false;
  props_.push_back(p);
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

bool Obj::remove_own(const Str* key) {
  const Property* p = find_own(key);
  if (p == nullptr || (p->flags & kConfigurable) == 0) return false;
  props_.erase(props_.begin() + (p - props_.data()));   // ordre d'insertion conservé
  reindex();
  return true;
}

bool Arr::put_index(Heap& h, uint32_t i, Value v) {
  if (i != 0xFFFFFFFFu) {
    if (i < dense_.size()) {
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
    p->value = v;
  } else if (!add_own(h, key, v, kDefaultData)) {
    return false;
  }
  if (i != 0xFFFFFFFFu && length_ < i + 1) length_ = i + 1;
  return true;
}

bool Arr::set_length(Heap& h, uint32_t n) {
  (void)h;
  if (n >= length_) {
    length_ = n;
    return true;
  }
  if (dense_.size() > n) dense_.resize(n);   // rétrécir ne change pas la capacité
  bool ok = true;
  uint32_t plancher = n;
  for (size_t j = 0; j < props_.size();) {
    uint32_t k = 0;
    if (parse_array_index(props_[j].key, k) && k >= n) {
      if (props_[j].flags & kConfigurable) {
        props_.erase(props_.begin() + static_cast<std::ptrdiff_t>(j));
        continue;
      }
      ok = false;                       // non configurable : la troncature s'arrête au-dessus
      plancher = std::max(plancher, k + 1);
    }
    ++j;
  }
  reindex();
  length_ = plancher;
  return ok;
}

}  // namespace sshos::web::js
