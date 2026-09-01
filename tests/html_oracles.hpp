#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"
#include "web/html/tokenizer.hpp"

// LE HARNAIS DES TROIS ORACLES DU §16.1, ÉCRIT AVANT LE TOKENISEUR COMPLET.
// Il vit dans tests/ et pas dans src/ : la comparaison de deux flux de jetons
// n'a aucun appelant de production, et un operator== sur html::Token dans src/
// serait une méthode née sans appelant -- le défaut apparu vingt-quatre fois
// sur ce projet.
//
// ⚠️ CE FICHIER EST UN EN-TÊTE, PAS UN `test_*.cpp` : le glob de
// CMakeLists.txt:26 ne prend que tests/test_*.cpp, et
// target_include_directories(termos_tests PRIVATE tests) (CMakeLists.txt:28)
// rend `#include "html_oracles.hpp"` disponible. Précédent : tests/harness.hpp
// et tests/fake_apps.hpp.
namespace oracles {

// xorshift64*, JAMAIS rand() ni l'horloge : un échec doit se rejouer depuis sa
// seule graine.
struct Rng {
  uint64_t s;
  uint64_t next() {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 0x2545F4914F6CDD1DULL;
  }
  uint32_t below(uint32_t n) { return static_cast<uint32_t>(next() % n); }
};

// L'AXE « N TRANCHES ALÉATOIRES » D'O1, ET SA SEULE SOURCE D'ALÉA. Les tailles
// sont dans [1, 16] : au-delà, un document de corpus tiendrait dans une seule
// tranche et l'axe ne dirait plus rien.
[[nodiscard]] inline std::vector<size_t> tranches_aleatoires(Rng& rng, size_t n) {
  std::vector<size_t> t;
  t.reserve(n);
  for (size_t i = 0; i < n; ++i) t.push_back(size_t{1} + rng.below(16));
  return t;
}

// UN JETON APLATI ET COMPARABLE.
// ⚠️ LES DÉCALAGES SONT UN CHAMP À PART, ET C'EST TOUTE LA STRUCTURE DES
// ORACLES : O1 compare des VALEURS (« le même flux quel que soit le
// calendrier »), O3 compare des ÉTENDUES (« la partition »). Les mélanger
// ferait qu'un défaut de rebasage se présenterait comme un défaut
// d'ordonnancement, et on chercherait dans le mauvais fichier. C'est pourquoi
// same_value() ignore offset/end et que same_stream() les compare SÉPARÉMENT,
// avec son propre message.
// ⚠️ `kind` EST UN ÉNUMÉRATEUR NOMMÉ, PAS `t.index()`. DEPUIS LA TÂCHE 5 LE
// VARIANT PORTE SIX ALTERNATIVES (quatre à la tâche 4) et `CharacterToken` a
// glissé de l'index 2 à l'index 4 : un cas qui comparerait `f.kind == 2`
// changerait de sens sans changer d'une ligne, et aucun compilateur ne le
// dirait. Les quatre champs `data`/`public_id`/`system_id`/`force_quirks`,
// posés dès la tâche 4, sont VIVANTS depuis la tâche 5 : `flatten()` les
// remplit désormais sans qu'une seule ligne de `same_value()` ni des cas
// d'oracle n'ait eu à bouger -- c'était tout l'intérêt de les avoir posés
// d'avance.
enum class Kind : uint8_t { Doctype, StartTag, EndTag, Comment, Character, Eof };

struct Flat {
  Kind kind = Kind::Eof;
  std::string name, data, public_id, system_id;
  char32_t ch = 0;
  bool self_closing = false, force_quirks = false;
  std::vector<std::pair<std::string, std::string>> attrs;
  size_t offset = 0, end = 0;

  [[nodiscard]] bool same_value(const Flat& o) const {
    return kind == o.kind && name == o.name && data == o.data &&
           public_id == o.public_id && system_id == o.system_id && ch == o.ch &&
           self_closing == o.self_closing && force_quirks == o.force_quirks &&
           attrs == o.attrs;
  }
  [[nodiscard]] std::string show() const {
    std::string s = "#" + std::to_string(static_cast<int>(kind)) +
                    " [" + std::to_string(offset) + "," +
                    std::to_string(end) + ")";
    if (!name.empty()) s += " <" + name + ">";
    if (ch != 0) s += " ch=U+" + std::to_string(static_cast<uint32_t>(ch));
    if (!data.empty()) s += " data=" + data;
    return s;
  }
};

// ⚠️ SIX BRANCHES DÉSORMAIS -- QUATRE À LA TÂCHE 4. LA TÂCHE 5 EN A AJOUTÉ
// DEUX, `DoctypeToken` et `CommentToken`, EN TÊTE DE CHAÎNE (l'ordre suit
// celui du variant, pour que ce fichier se relise contre tokenizer.hpp) : ET
// C'ÉTAIT LA SEULE LIGNE DE CE FICHIER QU'ELLE AVAIT À TOUCHER AVEC
// `corpus()`. Le `std::get_if` sur un type absent du variant ne compile pas :
// le garde est mécanique, pas une convention.
inline Flat flatten(const sshos::web::html::Token& t) {
  namespace h = sshos::web::html;
  Flat f;
  if (const auto* d = std::get_if<h::DoctypeToken>(&t)) {
    f.kind = Kind::Doctype;
    f.name = d->name; f.public_id = d->public_id; f.system_id = d->system_id;
    f.force_quirks = d->force_quirks; f.offset = d->offset; f.end = d->end;
  } else if (const auto* c0 = std::get_if<h::CommentToken>(&t)) {
    f.kind = Kind::Comment;
    f.data = c0->data; f.offset = c0->offset; f.end = c0->end;
  } else if (const auto* s = std::get_if<h::StartTagToken>(&t)) {
    f.kind = Kind::StartTag;
    f.name = s->name; f.self_closing = s->self_closing;
    for (const h::Attribute& a : s->attrs) f.attrs.emplace_back(a.name, a.value);
    f.offset = s->offset; f.end = s->end;
  } else if (const auto* e = std::get_if<h::EndTagToken>(&t)) {
    f.kind = Kind::EndTag;
    f.name = e->name; f.offset = e->offset; f.end = e->end;
  } else if (const auto* c = std::get_if<h::CharacterToken>(&t)) {
    f.kind = Kind::Character;
    f.ch = c->ch; f.offset = c->offset; f.end = c->end;
  } else if (const auto* e = std::get_if<h::EofToken>(&t)) {
    f.kind = Kind::Eof;
    f.offset = e->offset; f.end = e->end;
  }
  return f;
}

struct FeedPlan {
  // Les tailles successives des append(), CYCLIQUES. Vide = un seul bloc.
  std::vector<size_t> slices;
  // La source d'Interrupt rend vrai à CHAQUE consultation ; le pilote fait
  // reset() puis rappelle next(). Interrupt::poll() ne consulte qu'un passage
  // sur 256, donc la reprise est exercée tous les 256 octets consommés.
  bool interrupt_always = false;
  // 0 = le seuil de production (64 Kio). Sinon, ABAISSÉ pour que la tokenisation
  // compacte souvent. ⚠️ CE SEUIL-CI NE FAIT PAS CROISER COMPACTION ET
  // INSERTION : `compact()` ne dépend que de `pos_`, et `next()` compacte juste
  // après chaque incrément, donc en sortie de `next()` on a toujours
  // `pos_ <= max(compact_at_, kUnconsumeMargin)` -- au moment de l'écriture,
  // `compact()` ne PEUT pas se déclencher. Mesuré : 0 croisement sur les 249
  // plans d'O3 et sur le cas O2 « survives a compaction ». C'est
  // `compact_at_pendant_ecriture` ci-dessous qui fait croiser.
  size_t compact_at = 0;
  // L'insertion d'O2 : dès que pos() atteint write_at, pousser un point
  // d'insertion, écrire `write`, dépiler.
  size_t write_at = 0;
  std::string write;
  // LA LOI DE CONCATÉNATION, EXERCÉE PAR LE PILOTE : write("A"); write("B")
  // doit rendre exactement ce que rend write("AB"). Sans ce drapeau, le cas
  // « concaténation » comparerait deux exécutions du MÊME plan -- une égalité
  // vraie par construction, c'est-à-dire un test qui n'asserte rien.
  bool write_in_two_halves = false;
  // ⚠️ LE SEUL LEVIER QUI FAIT COÏNCIDER UNE COMPACTION ET UN POINT D'INSERTION
  // VIVANT, ET DONC LE SEUL QUI EXERCE LE REBASAGE (3). Le seuil descend JUSTE
  // APRÈS le `push`, sous `pos_` : la première écriture déclenche alors la
  // compaction, qui rebase le point, et la SECONDE écriture atterrit au point
  // rebasé. D'où `write_in_two_halves` : avec une écriture unique, le point est
  // rebasé puis dépilé sans que personne ne s'en serve, et le rebasage reste
  // invisible.
  // C'est exactement le scénario du J3 -- deux document.write d'un même script
  // avec une compaction entre les deux -- et au J2 il n'est atteignable que par
  // la couture, ce que la spec assume (§16.1 : « set_compact_at_for_tests()
  // n'est pas un confort »).
  size_t compact_at_pendant_ecriture = 0;
};

struct Run {
  std::vector<Flat> tokens;
  size_t midbuffer_insertions = 0;
  size_t compactions = 0;
  size_t interruptions = 0;
  size_t document_size = 0;
  size_t inserted_at = 0;
  // ⚠️ UN ORACLE À LUI TOUT SEUL : NeedInput sur un flux CLOS est un tokeniseur
  // qui ne lit pas closed(), c'est-à-dire LE défaut classique d'un tokeniseur
  // reprenable. Sans ce drapeau, le pilote bouclerait et le superviseur de
  // délai dirait « timeout », ce qui n'accuse personne.
  bool stuck = false;
  // ⚠️ LA STATISTIQUE DU CROISEMENT, ET C'EST LA PARADE DU MÊME GENRE QUE
  // `midbuffer_insertions`. « compactions > 0 » et « midbuffer_insertions > 0 »
  // sont deux vérités qui ne composent PAS : un lot peut compacter 2 739 fois et
  // insérer 246 fois SANS QU'UNE SEULE compaction ait lieu pendant qu'un point
  // est vivant -- mesuré, c'était le cas du premier jet. Un lot où ce
  // compteur-ci reste à zéro ÉCHOUE.
  size_t compactions_pendant_insertion = 0;
  // ⚠️ LE CONFLIT DE PARAMÈTRES, RENDU BRUYANT. `plan.slices` est IGNORÉ dès que
  // `plan.write` est non vide (voir la lettre d'O2 dans drive()). Un auteur qui
  // écrit `plan.slices = {1}; plan.write = "x";` obtiendrait sinon un plan qui a
  // l'air croisé et ne l'est pas, et un cas vert qui ne prouve pas ce qu'il
  // croit. Chaque cas asserte `!slices_ignores`.
  bool slices_ignores = false;
};

inline Run drive(std::string_view doc, const FeedPlan& plan) {
  using sshos::web::Interrupt;
  using sshos::web::html::InputStream;
  using sshos::web::html::Token;
  using sshos::web::html::Tokenizer;
  using sshos::web::html::Yield;

  Run r;
  InputStream in;
  if (plan.compact_at != 0) in.set_compact_at_for_tests(plan.compact_at);
  Tokenizer tok(in);
  Interrupt intr(plan.interrupt_always ? Interrupt::Source([] { return true; })
                                       : Interrupt::Source());

  size_t fed = 0, slice_i = 0;
  const bool avec_ecriture = !plan.write.empty();
  auto feed_more = [&]() {
    if (fed >= doc.size()) { in.close(); return; }
    size_t n = doc.size() - fed;
    if (!plan.slices.empty()) {
      n = plan.slices[slice_i++ % plan.slices.size()];
      if (n == 0) n = 1;
      if (n > doc.size() - fed) n = doc.size() - fed;
    }
    in.append(doc.substr(fed, n));
    fed += n;
    if (fed >= doc.size()) in.close();
  };

  // ⚠️ LA LETTRE D'O2 : « ALIMENTER D EN ENTIER ». La queue après write_at est
  // alors DÉJÀ en tampon et NON consommée, donc l'insertion tombe à
  // `at < buf_.size()` et fait un vrai memmove. Sans ça, l'oracle dégénère en
  // append nu -- l'une des deux formes dégénérées nommées au §16.1.
  if (avec_ecriture) { in.append(doc); fed = doc.size(); in.close(); }

  r.slices_ignores = avec_ecriture && !plan.slices.empty();

  bool ecrit = false;
  for (;;) {
    if (avec_ecriture && !ecrit && in.pos() >= plan.write_at) {
      // LE CROISEMENT SE MESURE ICI, ENTRE LE `push` ET LE `pop`, ET NULLE PART
      // AILLEURS : c'est la seule fenêtre où une compaction rebase un point
      // vivant.
      const size_t c_avant = in.compactions_for_tests();
      in.push_insertion_point();
      r.inserted_at = in.pos();
      if (plan.compact_at_pendant_ecriture != 0) {
        in.set_compact_at_for_tests(plan.compact_at_pendant_ecriture);
      }
      if (plan.write_in_two_halves) {
        const size_t moitie = plan.write.size() / 2;
        (void)in.write_at_insertion_point(std::string_view(plan.write).substr(0, moitie));
        (void)in.write_at_insertion_point(std::string_view(plan.write).substr(moitie));
      } else {
        (void)in.write_at_insertion_point(plan.write);
      }
      in.pop_insertion_point();
      r.compactions_pendant_insertion = in.compactions_for_tests() - c_avant;
      ecrit = true;
    }
    Token t;
    const Yield y = tok.next(t, intr);
    if (y == Yield::Token) { r.tokens.push_back(flatten(t)); continue; }
    if (y == Yield::Interrupted) { ++r.interruptions; intr.reset(); continue; }
    if (y == Yield::NeedInput) {
      if (in.closed()) { r.stuck = true; break; }
      feed_more();
      continue;
    }
    break;   // Yield::Done
  }
  r.midbuffer_insertions = in.midbuffer_insertions_for_tests();
  r.compactions = in.compactions_for_tests();
  r.document_size = doc.size() + (ecrit ? plan.write.size() : 0);
  return r;
}

// Rend une chaîne VIDE en cas d'accord, un diagnostic sinon : CHECK_EQ sur des
// std::string imprime la différence, ce qu'un CHECK(bool) ne fait pas.
//
// ⚠️ LES DÉCALAGES SONT TOUJOURS COMPARÉS. Une rédaction portait un paramètre
// `bool avec_decalages` dont TOUS les sites d'appel passaient `true` : un
// paramètre à valeur unique est une branche née sans producteur, le défaut
// signature de ce projet. Coupé plutôt que déclaré.
inline std::string same_stream(const Run& a, const Run& b) {
  if (a.tokens.size() != b.tokens.size()) {
    return "tailles : " + std::to_string(a.tokens.size()) + " vs " +
           std::to_string(b.tokens.size());
  }
  for (size_t i = 0; i < a.tokens.size(); ++i) {
    if (!a.tokens[i].same_value(b.tokens[i])) {
      return "jeton " + std::to_string(i) + " : " + a.tokens[i].show() + " vs " +
             b.tokens[i].show();
    }
    if (a.tokens[i].offset != b.tokens[i].offset || a.tokens[i].end != b.tokens[i].end) {
      return "etendue " + std::to_string(i) + " : " + a.tokens[i].show() + " vs " +
             b.tokens[i].show();
    }
  }
  return {};
}

inline std::string check_partition(const Run& r) {
  if (r.tokens.empty()) return "aucun jeton : le flux n'a meme pas rendu un EofToken";
  if (r.tokens.front().offset != 0) {
    return "tok[0].offset = " + std::to_string(r.tokens.front().offset) + ", attendu 0";
  }
  for (size_t i = 0; i + 1 < r.tokens.size(); ++i) {
    if (r.tokens[i].end != r.tokens[i + 1].offset) {
      return "trou/chevauchement en " + std::to_string(i) + " : " + r.tokens[i].show() +
             " puis " + r.tokens[i + 1].show();
    }
  }
  if (r.tokens.back().end != r.document_size) {
    return "tok.back().end = " + std::to_string(r.tokens.back().end) + ", taille = " +
           std::to_string(r.document_size);
  }
  return {};
}

// LE CORPUS. À la tâche 4 il n'employait que ce que le tokeniseur RÉDUIT de la
// tâche 2 savait faire (texte, balise ouvrante, attributs, balise fermante) :
// un oracle qui échoue parce que le code n'existe pas encore ne prouve rien.
// ⚠️ LA TÂCHE 5 L'ÉLARGIT ICI MÊME -- commentaires, DOCTYPE, RAWTEXT,
// `<script>` échappé, références de caractères -- et c'est la SEULE ligne de
// ce fichier qu'elle a eu à toucher avec `flatten()` : les sept cas d'oracle
// de la tâche 4 balaient automatiquement ce qui s'ajoute ici, sous les cinq
// calendriers.
inline const std::vector<std::string>& corpus() {
  static const std::vector<std::string> c = [] {
    std::vector<std::string> v = {
        "",
        "a",
        "<p>a</p>",
        "<p class=\"x y\" id=z>bonjour</p><p>deux</p>",
        "<div a=1 b='2' c>texte avec des espaces</div>",
        "<p>" + std::string(4096, 'x') + "</p>",
        "<a href=/suite>lien</a> et du texte apres",
        "<p><p><p>trois ouvertures sans fermeture",
        "</p>fermante orpheline",
        "<img/><br />",
        // ⚠️ LES QUATRE DOCUMENTS QUI SUIVENT ONT ÉTÉ AJOUTÉS APRÈS MESURE : sans
        // eux, O1 ne pouvait PAS voir les deux défauts qu'il déclare tuer.
        //
        // (1) MULTI-OCTETS. Les dix premiers documents sont intégralement ASCII,
        // donc `slices = {1}` ne coupait JAMAIS une séquence UTF-8, et retirer
        // `&& !in_.closed()` du site UTF-8 de tokenizer.cpp laissait la suite
        // ENTIÈRE à 1 697/0. Deux octets (é, à), trois (—, ★), quatre (𝔄).
        "<p>café naïf — à côté ★</p>",
        "<p title=\"𝔄\">𝔄 dans un attribut</p>",
        // (2) UNE SÉQUENCE UTF-8 TRONQUÉE PAR LA FIN DU DOCUMENT. C'est le seul
        // cas qui discrimine la LECTURE de closed() à ce site : `\xC3` attend un
        // second octet qui ne viendra jamais, et il faut closed() pour trancher
        // entre « pas encore » et « jamais ».
        "<p>a\xC3",
        // (3) UN DOCUMENT BALISÉ PLUS LONG QUE Interrupt::kPollInterval (256).
        // Sans lui, un seul document du corpus sur dix subissait une
        // interruption, et c'était 4 096 fois 'x' : AUCUNE interruption ne
        // tombait dans un nom de balise, dans une valeur d'attribut ni sur une
        // frontière de balise -- précisément là où la tâche 5 posera ses
        // soixante-treize états.
        [] {
          std::string t;
          for (int i = 0; i < 60; ++i) {
            t += "<p class=c" + std::to_string(i) + " id='i" + std::to_string(i) +
                 "'>mot" + std::to_string(i) + " été</p>";
          }
          return t;
        }(),
        // ---- ce que la tâche 5 ajoute : DOCTYPE, commentaires, RAWTEXT,
        // <script> echappe et double-echappe, references de caracteres ----
        "<!DOCTYPE html><p>a</p>",
        "<!DOCTYPE html PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"http://x/y.dtd\">",
        "<!doctype>", "<!DOCTYPE html SYSTEM 'x'>",
        // « GARBAGE » APRÈS LE NOM, NI PUBLIC NI SYSTEM : LE SEUL CHEMIN VERS
        // BogusDoctype. Ajouté après mesure de couverture (instrumentation
        // de la tâche 5) : sans lui, aucun cas -- ni la suite ordinaire, ni
        // le fuzz -- ne visitait cet état.
        "<!DOCTYPE html GARBAGE>",
        "<!-- un commentaire -->texte<!--->", "<!-->", "<!--<!-->", "<!--a--!>b",
        "<? bogus comment ?>", "</>", "</ >",
        "<style>a { x: '</styl' }</style>fin",
        "<title>&amp; dans du RCDATA</title>",
        "<script>var a = 1 < 2;</script>",
        "<script><!-- <script> imbrique </script> --></script>",
        "<script>a</scr" "ipt>b</script>",
        "<plaintext>tout <ce> qui suit est du texte",
        "&amp; &amp &notit; &not &lang &lang; &#65; &#x41; &#128; &#xD800; &#0; &unknown;",
        "<p a=\"&amp;\" b='&notit;' c=&amp>x</p>",
        "<textarea></textarea >",
        "<p>" + std::string(200, '&') + "</p>",
        "<!--" + std::string(4096, '-') + "-->",
        "<a " + std::string(300, 'b') + "=" + std::string(300, 'c') + ">",
    };
    return v;
  }();
  return c;
}

}  // namespace oracles
