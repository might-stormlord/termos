// src/web/js/natives_json.cpp -- LES DEUX INTRINSÈQUES DE JSON (tâche 13 ; ES5.1
// §15.12). JSON.parse et JSON.stringify sont des HABILLAGES de l'amorce
// (builtins_boot.cpp) : le réviseur (Walk, §15.12.2), toJSON et le remplaçant
// (§15.12.3) exécutent du JavaScript, qu'un natif n'appelle jamais (§9.5). Ici
// n'arrive que ce qui est déjà une chaîne.
//  - %JsonParse(texte) : la grammaire STRICTE de §15.12.1, ITÉRATIVE (une pile
//    explicite de conteneurs ouverts, jamais la récursion C++), bornée à
//    kMaxNestingDepth (SyntaxError nommée au-delà).
//  - %JsonQuote(s) : Quote (§15.12.3), un substitut ISOLÉ échappé (ES2019).
// ⚠️ ALLOUER D'ABORD, ÉCRIRE ENSUITE (R6) : les deux n'écrivent QUE dans des
// objets NEUFS -- interrompre ou refuser ne laisse que des déchets, rejouables
// sans réserve. Un objet en construction n'est tenu que par la pile C++ du
// natif : sûr, aucune collecte ne tombe dans une instruction (§9.2).
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "web/js/bornes.hpp"
#include "web/js/native.hpp"
#include "web/js/number.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

namespace {

Completion interrompu() { return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None}; }

Completion defaut(Vm& vm, std::u16string_view quoi) {
  return native_throw(vm, ErrorKind::TypeError, u"défaut de l'amorce : " + std::u16string(quoi));
}

std::u16string ascii16(const std::string& s) { return std::u16string(s.begin(), s.end()); }

// Un CONTENEUR OUVERT de l'analyse : l'objet ou le tableau, et (objet) la clé
// dont on lit la valeur.
struct Ouvert {
  Obj* conteneur = nullptr;
  bool tableau = false;
  Str* cle = nullptr;
};

// L'ANALYSEUR DE §15.12.1. Une seule boucle, une pile EXPLICITE (`ouverts_`) :
// cent mille `[` ne font jamais cent mille trames C++ (Review Focus n° 3).
class Analyse {
 public:
  Analyse(Vm& vm, Interrupt& in, std::u16string_view s) : vm_(vm), h_(vm.heap()), in_(in), s_(s) {}

  Completion executer();

 private:
  enum class Issue : uint8_t { Ok, Erreur, Arret, Tas, Trop };

  // POLL toutes les 1 024 unités consommées.
  [[nodiscard]] bool avancer(size_t n = 1) {
    i_ += n;
    travail_ += n;
    if (travail_ >= 1024) {
      travail_ = 0;
      in_.poll();
      if (in_.stopped()) return false;
    }
    return true;
  }
  // JSONWhiteSpace (§15.12.1.1) : tabulation, CR, LF, espace -- RIEN d'autre.
  [[nodiscard]] bool blancs() {
    while (i_ < s_.size() && (s_[i_] == u'\t' || s_[i_] == u'\r' || s_[i_] == u'\n' || s_[i_] == u' '))
      if (!avancer()) return false;
    return true;
  }
  Issue erreur(std::u16string m) {
    message_ = std::move(m);
    return Issue::Erreur;
  }
  Issue inattendu() {
    if (i_ >= s_.size()) return erreur(u"JSON.parse : fin de texte inattendue");
    return erreur(u"JSON.parse : caractère inattendu à la position " + ascii16(std::to_string(i_)));
  }
  Issue chaine(Value& out);
  Issue nombre(Value& out);
  Issue litteral(std::u16string_view mot, Value v, Value& out);
  Issue ajouter(const Ouvert& o, Value v);

  Vm& vm_;
  Heap& h_;
  Interrupt& in_;
  std::u16string_view s_;
  size_t i_ = 0;
  size_t travail_ = 0;
  std::u16string message_;
  std::vector<Ouvert> ouverts_;   // TEMPORAIRE, borné par kMaxNestingDepth
};

int chiffre_hexa(char16_t c) {
  if (c >= u'0' && c <= u'9') return c - u'0';
  if (c >= u'a' && c <= u'f') return c - u'a' + 10;
  if (c >= u'A' && c <= u'F') return c - u'A' + 10;
  return -1;
}

bool chiffre(char16_t c) { return c >= u'0' && c <= u'9'; }

// JSONString (§15.12.1.1) : ni quote simple, ni unité < U+0020 brute, ni `\x`,
// ni `\v`, ni `\0` -- seulement \" \\ \/ \b \f \n \r \t \uXXXX.
Analyse::Issue Analyse::chaine(Value& out) {
  // s_[i_] == '"'
  if (!avancer()) return Issue::Arret;
  std::u16string r;
  size_t debut = i_;
  bool echappe = false;
  for (;;) {
    if (i_ >= s_.size()) return erreur(u"JSON.parse : chaîne non terminée");
    const char16_t c = s_[i_];
    if (c == u'"') break;
    if (c < 0x20) return inattendu();
    if (c != u'\\') {
      if (!avancer()) return Issue::Arret;
      continue;
    }
    if (!echappe) {
      r.assign(s_.substr(debut, i_ - debut));
      echappe = true;
    } else {
      r.append(s_.substr(debut, i_ - debut));
    }
    if (!avancer()) return Issue::Arret;
    if (i_ >= s_.size()) return erreur(u"JSON.parse : chaîne non terminée");
    const char16_t e = s_[i_];
    char16_t u = 0;
    switch (e) {
      case u'"': u = u'"'; break;
      case u'\\': u = u'\\'; break;
      case u'/': u = u'/'; break;
      case u'b': u = u'\b'; break;
      case u'f': u = u'\f'; break;
      case u'n': u = u'\n'; break;
      case u'r': u = u'\r'; break;
      case u't': u = u'\t'; break;
      case u'u': {
        if (i_ + 4 >= s_.size()) return erreur(u"JSON.parse : échappement \\u incomplet");
        uint32_t v = 0;
        for (size_t k = 1; k <= 4; ++k) {
          const int d = chiffre_hexa(s_[i_ + k]);
          if (d < 0) {
            i_ += k;
            return inattendu();
          }
          v = v * 16 + static_cast<uint32_t>(d);
        }
        if (!avancer(4)) return Issue::Arret;
        u = static_cast<char16_t>(v);
        break;
      }
      default: return inattendu();
    }
    r += u;
    if (!avancer()) return Issue::Arret;
    debut = i_;
  }
  Str* x = nullptr;
  if (echappe) {
    r.append(s_.substr(debut, i_ - debut));
    x = h_.new_string(r);
  } else {
    x = h_.new_string(s_.substr(debut, i_ - debut));
  }
  if (x == nullptr) return Issue::Tas;
  if (!avancer()) return Issue::Arret;   // le '"' fermant
  out = Value::string(x);
  return Issue::Ok;
}

// JSONNumber (§15.12.1.1) : -? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?
// -- ni `+` de tête, ni `.5`, ni `5.`, ni zéro de tête, ni NaN ni Infinity. La
// grammaire VÉRIFIÉE, la valeur par texte_en_nombre (un StrDecimalLiteral).
Analyse::Issue Analyse::nombre(Value& out) {
  const size_t debut = i_;
  if (s_[i_] == u'-' && !avancer()) return Issue::Arret;
  if (i_ >= s_.size() || !chiffre(s_[i_])) return inattendu();
  if (s_[i_] == u'0') {
    if (!avancer()) return Issue::Arret;
  } else {
    while (i_ < s_.size() && chiffre(s_[i_]))
      if (!avancer()) return Issue::Arret;
  }
  if (i_ < s_.size() && s_[i_] == u'.') {
    if (!avancer()) return Issue::Arret;
    if (i_ >= s_.size() || !chiffre(s_[i_])) return inattendu();
    while (i_ < s_.size() && chiffre(s_[i_]))
      if (!avancer()) return Issue::Arret;
  }
  if (i_ < s_.size() && (s_[i_] == u'e' || s_[i_] == u'E')) {
    if (!avancer()) return Issue::Arret;
    if (i_ < s_.size() && (s_[i_] == u'+' || s_[i_] == u'-') && !avancer()) return Issue::Arret;
    if (i_ >= s_.size() || !chiffre(s_[i_])) return inattendu();
    while (i_ < s_.size() && chiffre(s_[i_]))
      if (!avancer()) return Issue::Arret;
  }
  out = Value::number(texte_en_nombre(s_.substr(debut, i_ - debut)));
  return Issue::Ok;
}

Analyse::Issue Analyse::litteral(std::u16string_view mot, Value v, Value& out) {
  if (s_.substr(i_, mot.size()) != mot) return inattendu();
  if (!avancer(mot.size())) return Issue::Arret;
  out = v;
  return Issue::Ok;
}

// LA VALEUR `v` DANS LE CONTENEUR OUVERT `o` : un indice de plus, ou la clé.
// Clés en double : la DERNIÈRE gagne, à la place de la première (l'ordre
// d'énumération est celui de la première occurrence, comme un littéral d'objet).
// `__proto__` est une clé ordinaire (§20.3 : aucun mutateur de prototype, R7).
Analyse::Issue Analyse::ajouter(const Ouvert& o, Value v) {
  if (o.tableau) {
    Arr* a = static_cast<Arr*>(o.conteneur);
    if (!a->put_index(h_, a->length(), v)) return Issue::Tas;
    return Issue::Ok;
  }
  if (Property* p = o.conteneur->find_own(o.cle)) {
    o.conteneur->set_own_value(p, v);
    return Issue::Ok;
  }
  if (o.conteneur->own_count() >= Obj::kMaxOwnProperties) return Issue::Trop;
  if (!o.conteneur->add_own(h_, o.cle, v, kDefaultData)) return Issue::Tas;
  return Issue::Ok;
}

// LA BOUCLE. Deux états : on attend une VALEUR (`valeur`), ou une valeur vient
// d'être lue et l'on décide de la suite (`v` lue).
Completion Analyse::executer() {
  Issue r = Issue::Ok;
  Value v;
  // ⚠️ UNE BOUCLE, JAMAIS LA RÉCURSION : `[` et `{` empilent, `]` et `}` dépilent.
  for (;;) {
    // --- une VALEUR attendue ---
    if (!blancs()) return interrompu();
    if (i_ >= s_.size()) { r = inattendu(); break; }
    const char16_t c = s_[i_];
    bool ouvert = false;
    if (c == u'{' || c == u'[') {
      if (ouverts_.size() >= kMaxNestingDepth) {
        r = erreur(u"JSON.parse : imbrication trop profonde (plus de " + ascii16(std::to_string(kMaxNestingDepth)) +
                   u" niveaux)");
        break;
      }
      Ouvert o;
      o.tableau = c == u'[';
      o.conteneur = o.tableau ? static_cast<Obj*>(h_.new_array(vm_.intrinsics().array_proto))
                              : static_cast<Obj*>(h_.new_object(vm_.intrinsics().object_proto));
      if (o.conteneur == nullptr) { r = Issue::Tas; break; }
      if (!avancer() || !blancs()) return interrompu();
      const char16_t fin = o.tableau ? u']' : u'}';
      if (i_ < s_.size() && s_[i_] == fin) {
        if (!avancer()) return interrompu();
        v = Value::object(o.conteneur);
      } else {
        ouverts_.push_back(o);
        ouvert = true;
      }
    } else if (c == u'"') {
      r = chaine(v);
    } else if (c == u'-' || chiffre(c)) {
      r = nombre(v);
    } else if (c == u't') {
      r = litteral(u"true", Value::boolean(true), v);
    } else if (c == u'f') {
      r = litteral(u"false", Value::boolean(false), v);
    } else if (c == u'n') {
      r = litteral(u"null", Value::null(), v);
    } else {
      r = inattendu();
    }
    if (r != Issue::Ok) break;
    // Un objet ouvert NON vide : sa première clé, puis la valeur.
    bool cle_attendue = ouvert && !ouverts_.back().tableau;
    // --- une valeur LUE : la ranger, puis `,` ou la fermeture ---
    while (!ouvert || cle_attendue) {
      if (cle_attendue) {
        if (!blancs()) return interrompu();
        if (i_ >= s_.size() || s_[i_] != u'"') { r = inattendu(); break; }
        Value k;
        r = chaine(k);
        if (r != Issue::Ok) break;
        if (!blancs()) return interrompu();
        if (i_ >= s_.size() || s_[i_] != u':') { r = inattendu(); break; }
        if (!avancer()) return interrompu();
        ouverts_.back().cle = k.as_str();
        cle_attendue = false;
        break;   // la valeur de cette clé
      }
      if (ouverts_.empty()) {
        // LA RACINE : seuls des blancs peuvent suivre.
        if (!blancs()) return interrompu();
        if (i_ != s_.size()) { r = inattendu(); break; }
        return native_value(v);
      }
      Ouvert& o = ouverts_.back();
      r = ajouter(o, v);
      if (r != Issue::Ok) break;
      if (!blancs()) return interrompu();
      if (i_ < s_.size() && s_[i_] == u',') {
        if (!avancer()) return interrompu();
        // Après la virgule, une VALEUR (ou une clé) : `[1,]` et `{"a":1,}` sont refusés là.
        if (!o.tableau) { cle_attendue = true; continue; }
        break;
      }
      if (i_ < s_.size() && s_[i_] == (o.tableau ? u']' : u'}')) {
        if (!avancer()) return interrompu();
        v = Value::object(o.conteneur);
        ouverts_.pop_back();
        continue;
      }
      r = inattendu();
      break;
    }
    if (r != Issue::Ok) break;
  }
  switch (r) {
    case Issue::Arret: return interrompu();
    case Issue::Tas: return native_heap_refusal();
    case Issue::Trop: return native_throw(vm_, ErrorKind::RangeError, u"JSON.parse : trop de propriétés sur un objet");
    case Issue::Erreur: return native_throw(vm_, ErrorKind::SyntaxError, message_);
    case Issue::Ok: break;
  }
  return native_value(v);   // inatteignable : la boucle ne sort qu'en erreur ou par la racine
}

char16_t hexa_minuscule(unsigned d) { return static_cast<char16_t>(d < 10 ? u'0' + d : u'a' + (d - 10)); }

void ajouter_u(std::u16string& r, char16_t c) {
  r += u"\\u";
  for (int k = 12; k >= 0; k -= 4) r += hexa_minuscule((c >> k) & 0xF);
}

}  // namespace

// %JsonParse(texte) (ES5.1 §15.12.2 étapes 1-3) : `texte` DÉJÀ une chaîne
// (l'habillage a fait %ToString). Rend la valeur ; une SyntaxError nommée si le
// texte n'est pas du JSON strict, ou s'il imbrique plus de kMaxNestingDepth niveaux.
Completion intr_json_parse(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (argc < 1 || !argv[0].is_string()) return defaut(vm, u"%JsonParse(texte)");
  Analyse a(vm, in, argv[0].as_str()->view());
  return a.executer();
}

// %JsonQuote(s) (ES5.1 §15.12.3, Quote) : `"`, `\`, \b \f \n \r \t, toute autre
// unité < U+0020 en \u00xx minuscule.
// ⚠️ ÉCART DÉLIBÉRÉ À ES5.1, aligné sur les navigateurs : un substitut ISOLÉ
// (U+D800-U+DFFF sans sa moitié) s'écrit ÉCHAPPÉ, `\ud800` en minuscules --
// ES5.1 ne l'échappe pas ; ES2019 (« JSON.stringify bien formé ») le fait, comme
// tous les navigateurs actuels, et la sortie reste convertible en UTF-8 sans
// perte au pont. Une PAIRE valide s'écrit telle quelle. (Ruling du 29 octobre ;
// l'attribution du §12.5 est corrigée en 17b.)
// Au-delà de Str::kMaxLength : RangeError. Poll toutes les 1 024 unités.
Completion intr_json_quote(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (argc < 1 || !argv[0].is_string()) return defaut(vm, u"%JsonQuote(chaîne)");
  const std::u16string_view s = argv[0].as_str()->view();
  std::u16string r;
  r.reserve(s.size() + 2);
  r += u'"';
  for (size_t i = 0; i < s.size(); ++i) {
    if ((i & 1023) == 1023) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    const char16_t c = s[i];
    switch (c) {
      case u'"': r += u"\\\""; break;
      case u'\\': r += u"\\\\"; break;
      case u'\b': r += u"\\b"; break;
      case u'\f': r += u"\\f"; break;
      case u'\n': r += u"\\n"; break;
      case u'\r': r += u"\\r"; break;
      case u'\t': r += u"\\t"; break;
      default:
        if (c < 0x20) {
          ajouter_u(r, c);
        } else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
          r += c;   // une PAIRE valide : telle quelle
          r += s[++i];
        } else if (c >= 0xD800 && c <= 0xDFFF) {
          ajouter_u(r, c);   // un substitut ISOLÉ : échappé (ES2019, voir plus haut)
        } else {
          r += c;
        }
    }
    if (r.size() + 1 > Str::kMaxLength)
      return native_throw(vm, ErrorKind::RangeError, u"JSON.stringify : chaîne trop longue");
  }
  r += u'"';
  Str* x = vm.heap().new_string(r);
  if (x == nullptr) return native_heap_refusal();
  return native_value(Value::string(x));
}

}  // namespace sshos::web::js
