#include "web/html/tokenizer.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "common/utf8.hpp"
#include "web/html/entities.hpp"
#include "web/text/encoding.hpp"

namespace sshos::web::html {
namespace {

[[nodiscard]] bool alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
[[nodiscard]] bool alnum(int c) { return alpha(c) || (c >= '0' && c <= '9'); }
[[nodiscard]] bool ws(int c) { return c == '\t' || c == '\n' || c == '\f' || c == ' '; }
[[nodiscard]] char bas(int c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); }
constexpr char32_t kFffd = 0xFFFD;

// LA LONGUEUR NOMINALE D'UNE SÉQUENCE UTF-8 D'APRÈS SON OCTET DE TÊTE. Reprise
// à l'identique du tokeniseur réduit (tâches 2/4) : une continuation isolée
// vaut un octet, un U+FFFD -- le décodeur durci (common/utf8.hpp) fait le
// reste du travail de validation.
[[nodiscard]] size_t nominal_length(int lead) {
  const auto b = static_cast<unsigned>(lead);
  if (b < 0x80) return 1;
  if ((b & 0xE0) == 0xC0) return 2;
  if ((b & 0xF0) == 0xE0) return 3;
  if ((b & 0xF8) == 0xF0) return 4;
  return 1;  // continuation isolée : un octet, un U+FFFD
}

}  // namespace

TokState Tokenizer::state_for_tests() const { return state_; }

void Tokenizer::set_content_mode(ContentMode m, std::string_view appropriate_end_tag) {
  // POSÉS PAR LE CONSTRUCTEUR D'ARBRE, jamais devinés ici -- c'est le WHATWG qui
  // l'exige, et c'est ce qui rend les deux modules séparables : le tokeniseur ne
  // connaît PAS la liste des éléments concernés.
  //
  // ⚠️ RÉSIDU DÉCLARÉ : `mode_` N'EST JAMAIS REMIS À `Data`. Cette fonction en
  // est le seul écrivain ; après `</title>` ou `</script>`, le tokeniseur
  // revient de lui-même à `state_ = TokState::Data` mais `mode_` GARDE son
  // ancienne valeur, et trois retours de repli la lisent encore. Vérifié
  // inoffensif aujourd'hui -- chacun de ces trois sites n'est atteignable que
  // depuis un état qui implique DÉJÀ le mode correspondant -- mais c'est
  // exactement la SECONDE AUTORITÉ sur un même fait que
  // `tree_builder.cpp` refuse par écrit à quelques lignes de son
  // `switch_to()` (« un `switch_to(Data)` ajouté ici serait une SECONDE
  // autorité sur le même état, et les deux divergeraient sur
  // `<title>a<title>b` »). La forme qui ferme la dette est de dériver ces
  // trois retours de `state_` plutôt que de `mode_` ; ce paragraphe DOIT être
  // retiré ce jour-là.
  mode_ = m;
  appropriate_end_tag_.assign(appropriate_end_tag);
  switch (m) {
    case ContentMode::Data:       state_ = TokState::Data; break;
    case ContentMode::Rcdata:     state_ = TokState::Rcdata; break;
    case ContentMode::Rawtext:    state_ = TokState::Rawtext; break;
    case ContentMode::ScriptData: state_ = TokState::ScriptData; break;
    case ContentMode::Plaintext:  state_ = TokState::Plaintext; break;
  }
}

Yield Tokenizer::next(Token& out, Interrupt& in) {
  for (;;) {
    if (!out_.empty()) {
      out = std::move(out_.front());
      out_.pop_front();
      return Yield::Token;
    }
    if (done_) return Yield::Done;
    switch (step(in)) {
      case Step::Continue:    break;
      case Step::NeedInput:   return Yield::NeedInput;
      case Step::Interrupted: return Yield::Interrupted;   // L'ÉTAT RESTE REPRENABLE
    }
  }
}

// L'ÉTENDUE DE CHAQUE JETON, ET C'EST L'ORACLE O3 QUI LA JUGE : `token_offset_`
// est TOUJOURS la fin du jeton précédent, et `end` est TOUJOURS in_.pos() au
// moment de l'émission. La partition tient donc PAR CONSTRUCTION -- et c'est
// voulu : ce qu'O3 vérifie alors, ce n'est plus l'arithmétique du tokeniseur,
// c'est que `InputStream::pos()` reste un décalage DOCUMENT à travers la
// compaction. C'est exactement ce qu'on veut qu'elle tue.
void Tokenizer::emit(Token t) {
  const size_t fin = in_.pos();
  std::visit([&](auto& tok) { tok.offset = token_offset_; tok.end = fin; }, t);
  token_offset_ = fin;
  if (std::holds_alternative<EofToken>(t)) done_ = true;
  out_.push_back(std::move(t));
  if (out_.size() > max_out_) max_out_ = out_.size();
}

// Émet UN CharacterToken PAR OCTET, avec une étendue d'un octet chacun. C'est ce
// que « flush code points consumed as a character reference » exige quand la
// référence n'en était pas une : les octets sont dans le flux, contigus, et
// chacun doit porter SON décalage -- sinon O3 voit un trou.
// ⚠️ TOUJOURS APPELÉE SUR DE L'ASCII PUR (syntaxe des références de
// caractères, ou fragments de balisage reconstitués comme "<!" ou "</") :
// aucun appelant ne lui passe jamais un octet issu d'une séquence UTF-8
// multi-octets, donc un octet vaut ici un point de code.
//
// ⚠️ LE PREMIER OCTET ABSORBE L'ÉCART ENTRE `token_offset_` ET `depuis`, ET CE
// N'EST PAS UNE MARGE DE SÉCURITÉ : un trou existe dès qu'une construction
// PRÉCÉDENTE a été engloutie SANS émettre de jeton (`</>`, une fermante `</>`
// bogue, etc. -- §7.2, décision « rien du tout »). `depuis` (typiquement
// `tag_start_`) ne connaît que la position du fragment COURANT, jamais celle
// d'un engloutissement antérieur ; `token_offset_`, lui, EST par contrat « la
// fin du jeton précédent » (voir emit()). Trouvé par O3 en fuzzing (tâche 5) :
// sans ce recalage, `<!DOCTYPE html></><<p>` laissait un trou de trois octets
// entre le DoctypeToken et le `<` littéral émis pour le second `<` du `<<p>`.
void Tokenizer::emit_literal(std::string_view s, size_t depuis) {
  const size_t debut_reel = token_offset_;
  for (size_t i = 0; i < s.size(); ++i) {
    CharacterToken c;
    c.ch = static_cast<unsigned char>(s[i]);
    c.offset = (i == 0) ? debut_reel : depuis + i;
    c.end = depuis + i + 1;
    out_.push_back(c);
  }
  if (out_.size() > max_out_) max_out_ = out_.size();
  token_offset_ = depuis + s.size();
}

// UNE RÉFÉRENCE RÉSOLUE PEUT RENDRE DEUX POINTS DE CODE POUR UNE SEULE ÉTENDUE
// SOURCE. RÈGLE, ET ELLE EST CELLE QUE text_in_range() LIRA : LE PREMIER porte
// TOUTE l'étendue de la référence, le SECOND porte une étendue VIDE à sa fin.
// La partition d'O3 reste exacte (une étendue vide ne casse pas
// `tok[i].end == tok[i+1].offset`), et une sélection qui attrape le premier
// attrape la référence entière -- ce qui est le comportement voulu : on ne
// sélectionne pas la moitié d'un `&NotEqualTilde;`.
// ⚠️ IL N'Y A PLUS DE PARAMÈTRE `debut`, ET C'EST LA DOCTRINE DU DÉPÔT : il
// n'était JAMAIS LU, et ses deux sites d'appel passaient tous deux
// `char_ref_start_`. « Un paramètre à valeur unique est une branche née sans
// producteur, le défaut signature de ce projet. Coupé plutôt que déclaré »
// (tests/html_oracles.hpp). Celui-ci était à la fois à valeur unique ET non
// lu. Le recalage se fait sur `token_offset_`, comme dans emit_literal().
void Tokenizer::emit_resolved(char32_t a, char32_t b, size_t fin) {
  CharacterToken c1; c1.ch = a; c1.offset = token_offset_; c1.end = fin;
  out_.push_back(c1);
  if (b != 0) {
    CharacterToken c2; c2.ch = b; c2.offset = fin; c2.end = fin;
    out_.push_back(c2);
  }
  if (out_.size() > max_out_) max_out_ = out_.size();
  token_offset_ = fin;
}

int Tokenizer::match_ahead(std::string_view s, bool sans_casse) const {
  for (size_t k = 0; k < s.size(); ++k) {
    const int c = in_.peek(k);
    if (c < 0) return in_.closed() ? 0 : -1;   // ⚠️ -1 SEULEMENT SI PAS CLOS
    const char x = sans_casse ? bas(c) : static_cast<char>(c);
    const char y = sans_casse ? bas(s[k]) : s[k];
    if (x != y) return 0;
  }
  return 1;
}

// ⚠️ CONSOMME PLUSIEURS OCTETS SANS REPASSER PAR LE poll() DE step() ENTRE
// DEUX : la garde d'interruption de step() ("in.poll(); if (in.stopped())")
// s'applique donc au grain du POINT DE CODE pour ces onze états, pas
// strictement à celui de l'octet -- une différence d'AU PLUS trois octets
// (le plus long point de code UTF-8), invisible au budget de 100 ms du §14.3
// et au cas qui discrimine "une fois par octet consommé"
// (web_html_tokenizer_polls_interrupt_once_par_octet_consomme, sur un
// commentaire tout-ASCII, non affecté). Un point de code partiellement
// consommé n'aurait de toute façon aucune représentation dans l'état de la
// classe : le traiter comme indivisible est le choix le plus sûr, pas une
// facilité.
Tokenizer::Step Tokenizer::consume_char() {
  const int lead = in_.peek();
  if (lead == 0) {
    (void)in_.next();
    CharacterToken t;
    t.ch = kFffd;
    emit(t);
    return Step::Continue;
  }
  const size_t besoin = nominal_length(lead);
  std::string sequence;
  for (size_t k = 0; k < besoin; ++k) {
    const int b = in_.peek(k);
    if (b < 0) break;
    sequence += static_cast<char>(b);
  }
  // MÊME LECTURE DE closed() QUE match_ahead() : une séquence UTF-8 coupée par
  // une frontière de tranche n'est PAS une séquence tronquée.
  if (sequence.size() < besoin && !in_.closed()) return Step::NeedInput;
  char32_t cp = 0;
  const size_t used = utf8_decode(sequence, 0, cp);
  for (size_t k = 0; k < used; ++k) (void)in_.next();
  CharacterToken t;
  t.ch = cp;
  emit(t);
  return Step::Continue;
}

// UN CRÉNEAU D'ATTRIBUT NEUF -- OU LE SEAU, AU-DELÀ DU PLAFOND.
// Voir `kMaxAttributs` (tokenizer.hpp) pour ce que le plafond borne.
void Tokenizer::nouvel_attribut(std::string nom) {
  if (attrs_.size() < kMaxAttributs) {
    attrs_.push_back(Attribute{std::move(nom), ""});
    attr_index_ = attrs_.size() - 1;
    return;
  }
  // LE SEAU : UN SEUL créneau, réutilisé, et jeté par finish_tag(). Les états
  // d'attribut continuent d'écrire dans `attrs_[attr_index_]` sans savoir
  // qu'ils écrivent dans le vide -- aucune branche de plus dans les six états
  // chauds, et `attr_value()` reste une seule ligne.
  if (attrs_.size() == kMaxAttributs) attrs_.push_back(Attribute{});
  attrs_[kMaxAttributs] = Attribute{std::move(nom), ""};
  attr_index_ = kMaxAttributs;
}

// La règle du doublon WHATWG, appliquée à l'émission : LE PREMIER GAGNE, ce qui,
// en analyse par ajout seul, EST l'ordre d'arbre.
//
// ⚠️ EN DEUX PASSES ET PAR ENSEMBLE, ET C'ÉTAIT UN DÉNI DE SERVICE. La
// rédaction d'origine cherchait chaque nom par `std::any_of` sur les
// attributs déjà retenus : N noms DISTINCTS coûtaient N²/2 comparaisons de
// `std::string`, **dans un seul `step()`, APRÈS le `in.poll()`** -- donc
// inarrêtable. Mesuré par la revue finale : `<a x0 … x39999>` (273 Ko)
// prenait **9 742 ms**, pire intervalle entre deux consultations d'Interrupt
// **9 723,9 ms** contre un budget de 100 ms (§14.3) ; à 8 Mio,
// l'extrapolation donnait des heures, et `Stop` n'aboutissait pas.
//
// ⚠️ LA PREMIÈRE PASSE NE TOUCHE PAS `attrs_`, ET C'EST CE QUI REND LES VUES
// SÛRES : `std::string_view(attrs_[i].name)` pointe dans un `std::string` que
// rien ne déplace tant qu'on n'a rien déplacé. Insérer la vue APRÈS le
// `std::move` la ferait pendre ; l'insérer dans `s->attrs` la ferait pendre à
// la première réallocation du vecteur (chaîne SSO déplacée avec l'élément) --
// les deux formes « évidentes » sont fausses, celle-ci ne l'est pas.
void Tokenizer::finish_tag() {
  if (auto* s = std::get_if<StartTagToken>(&*current_)) {
    // Le seau (créneau kMaxAttributs) n'est JAMAIS émis.
    const size_t n = attrs_.size() < kMaxAttributs ? attrs_.size() : kMaxAttributs;
    std::unordered_set<std::string_view> vus;
    vus.reserve(n * 2);
    std::vector<size_t> garder;
    garder.reserve(n);
    for (size_t i = 0; i < n; ++i) {
      if (vus.insert(std::string_view(attrs_[i].name)).second) garder.push_back(i);
    }
    s->attrs.reserve(garder.size());
    for (const size_t i : garder) s->attrs.push_back(std::move(attrs_[i]));
    s->self_closing = self_closing_;
  }
  // ⚠️ POUR UNE BALISE FERMANTE, attrs_ ET self_closing_ SONT JETÉS, ET C'EST
  // LA NORME : les attributs d'une balise fermante sont une erreur d'analyse.
  // §15.2 les a coupés du type ; ils sont parcourus ici pour être perdus.
  attrs_.clear();
  self_closing_ = false;
  emit(std::move(*current_));
  current_.reset();
}

bool Tokenizer::in_attribute_return_state() const {
  return return_state_ == TokState::AttributeValueDoubleQuoted ||
         return_state_ == TokState::AttributeValueSingleQuoted ||
         return_state_ == TokState::AttributeValueUnquoted;
}

std::string& Tokenizer::attr_value() { return attrs_[attr_index_].value; }

Tokenizer::Step Tokenizer::step(Interrupt& in) {
  // ⚠️ UNE FOIS PAR OCTET CONSOMMÉ, EN UN SEUL ENDROIT -- pas une fois par
  // JETON ÉMIS. Trois familles d'états peuvent avaler 8 Mio sans produire un
  // seul jeton (RAWTEXT/ScriptData, Comment, BogusComment) ; un poll() par
  // jeton ne les couvrirait pas du tout. poll() ne consulte sa source qu'un
  // passage sur kPollInterval (256), donc le grain de l'octet est GRATUIT --
  // c'est la transposition exacte du grain du GLYPHE de wrap_line()
  // (page.cpp, ruling T7-R3 du J1).
  in.poll();
  if (in.stopped()) return Step::Interrupted;   // AVANT toute consommation :
                                                // l'état reste tel quel
  const int c = in_.peek();
  const bool eof = (c < 0);
  if (eof && !in_.closed()) return Step::NeedInput;

  switch (state_) {
    // ---------------------------------------------------------------- texte
    case TokState::Data:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '&') { return_state_ = TokState::Data; state_ = TokState::CharacterReference;
                      char_ref_start_ = in_.pos(); temp_ = "&"; (void)in_.next();
                      return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next(); state_ = TokState::TagOpen;
                      return Step::Continue; }
      return consume_char();

    case TokState::Rcdata:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '&') { return_state_ = TokState::Rcdata; state_ = TokState::CharacterReference;
                      char_ref_start_ = in_.pos(); temp_ = "&"; (void)in_.next();
                      return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      state_ = TokState::RcdataLessThanSign; return Step::Continue; }
      return consume_char();

    case TokState::Rawtext:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      state_ = TokState::RawtextLessThanSign; return Step::Continue; }
      return consume_char();

    case TokState::ScriptData:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      state_ = TokState::ScriptDataLessThanSign; return Step::Continue; }
      return consume_char();

    case TokState::Plaintext:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      return consume_char();

    // ------------------------------------------------------------- balises
    case TokState::TagOpen:
      if (eof) { emit_literal("<", tag_start_); emit(EofToken{}); return Step::Continue; }
      if (c == '!') { (void)in_.next(); state_ = TokState::MarkupDeclarationOpen;
                      return Step::Continue; }
      if (c == '/') { (void)in_.next(); state_ = TokState::EndTagOpen; return Step::Continue; }
      if (alpha(c)) { current_ = StartTagToken{}; std::get<StartTagToken>(*current_).name.clear();
                      state_ = TokState::TagName; return Step::Continue; }
      if (c == '?') { current_ = CommentToken{}; state_ = TokState::BogusComment;
                      return Step::Continue; }
      emit_literal("<", tag_start_);          // `<` littéral, et on RECONSOMME
      state_ = TokState::Data;
      return Step::Continue;

    case TokState::EndTagOpen:
      if (eof) { emit_literal("</", tag_start_); emit(EofToken{}); return Step::Continue; }
      if (alpha(c)) { current_ = EndTagToken{}; state_ = TokState::TagName;
                      return Step::Continue; }
      // `</>` : RIEN DU TOUT (§ tag open state, WHATWG), et `token_offset_`
      // ⚠️ NE DOIT PAS AVANCER ICI. C'est un vrai bug trouvé par O3 en fuzzing
      // (tâche 5) : avancer token_offset_ sans jamais émettre de jeton laisse
      // un TROU dans la partition -- le prochain jeton démarrerait après ces
      // octets engloutis au lieu de les absorber. Ne rien toucher laisse
      // token_offset_ où il était ; le PROCHAIN jeton émis (quel qu'il soit)
      // absorbe alors naturellement `</>` dans son propre `offset`, et la
      // partition reste exacte.
      if (c == '>') { (void)in_.next(); state_ = TokState::Data; return Step::Continue; }
      current_ = CommentToken{};
      state_ = TokState::BogusComment;
      return Step::Continue;

    case TokState::TagName: {
      if (eof) { emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (ws(c)) { state_ = TokState::BeforeAttributeName; return Step::Continue; }
      if (c == '/') { state_ = TokState::SelfClosingStartTag; return Step::Continue; }
      if (c == '>') { finish_tag(); state_ = TokState::Data; return Step::Continue; }
      std::string& n = std::holds_alternative<StartTagToken>(*current_)
                           ? std::get<StartTagToken>(*current_).name
                           : std::get<EndTagToken>(*current_).name;
      if (c == 0) { n += "\xEF\xBF\xBD"; }
      else { n += bas(c); }
      return Step::Continue;
    }

    // ------------------------ RCDATA / RAWTEXT / SCRIPT : la fermante propre
    // Les trois familles partagent EXACTEMENT la même forme ; elles sont
    // écrites trois fois parce que la norme les nomme trois fois et que les
    // fusionner rendrait un correctif de l'une invisible dans les deux autres.
    case TokState::RcdataLessThanSign:
    case TokState::RawtextLessThanSign:
    case TokState::ScriptDataLessThanSign: {
      const bool script = (state_ == TokState::ScriptDataLessThanSign);
      if (!eof && c == '/') { (void)in_.next(); temp_.clear();
                              state_ = (state_ == TokState::RcdataLessThanSign)
                                           ? TokState::RcdataEndTagOpen
                                           : (state_ == TokState::RawtextLessThanSign
                                                  ? TokState::RawtextEndTagOpen
                                                  : TokState::ScriptDataEndTagOpen);
                              return Step::Continue; }
      if (script && !eof && c == '!') { (void)in_.next();
                                        emit_literal("<!", tag_start_);
                                        state_ = TokState::ScriptDataEscapeStart;
                                        return Step::Continue; }
      emit_literal("<", tag_start_);
      state_ = script ? TokState::ScriptData
                      : (mode_ == ContentMode::Rcdata ? TokState::Rcdata : TokState::Rawtext);
      return Step::Continue;
    }

    case TokState::RcdataEndTagOpen:
    case TokState::RawtextEndTagOpen:
    case TokState::ScriptDataEndTagOpen:
      if (!eof && alpha(c)) {
        current_ = EndTagToken{};
        state_ = (state_ == TokState::RcdataEndTagOpen)
                     ? TokState::RcdataEndTagName
                     : (state_ == TokState::RawtextEndTagOpen ? TokState::RawtextEndTagName
                                                              : TokState::ScriptDataEndTagName);
        return Step::Continue;
      }
      emit_literal("</", tag_start_);
      state_ = (mode_ == ContentMode::Rcdata) ? TokState::Rcdata
             : (mode_ == ContentMode::ScriptData ? TokState::ScriptData : TokState::Rawtext);
      return Step::Continue;

    case TokState::RcdataEndTagName:
    case TokState::RawtextEndTagName:
    case TokState::ScriptDataEndTagName:
    case TokState::ScriptDataEscapedEndTagName: {
      // « APPROPRIATE END TAG » : la fermante ne compte QUE si son nom est
      // celui que le constructeur d'arbre a annoncé. `</styl>` dans un <style>
      // reste du texte, et c'est le cas qui le prouve.
      EndTagToken& e = std::get<EndTagToken>(*current_);
      if (!eof && alnum(c)) {
        (void)in_.next();
        e.name += bas(c);
        temp_ += static_cast<char>(c);
        // ⚠️ PURGE DÈS QUE LE NOM NE PEUT PLUS CORRESPONDRE, ET C'EST UNE
        // ÉQUIVALENCE EXACTE : `e.name` ne fait que GRANDIR, donc une fois
        // plus long que `appropriate_end_tag_` il ne pourra JAMAIS lui être
        // égal -- les octets qui suivent seraient de toute façon rendus un à
        // un par l'état de texte, aux MÊMES décalages. Sans cette purge,
        // `temp_` grandit avec le document et `emit_literal("</" + temp_)`
        // pousse d'un coup un `html::Token` de 128 octets PAR OCTET :
        // mesuré par la revue finale, `<title></` suivi de 4 Mo de `a` faisait
        // **+534 Mo de RSS** pour une file de jetons que rien ne plafonnait.
        if (temp_.size() <= appropriate_end_tag_.size()) return Step::Continue;
        emit_literal("</" + temp_, tag_start_);
        current_.reset();
        state_ = (state_ == TokState::ScriptDataEscapedEndTagName)
                     ? TokState::ScriptDataEscaped
                     : (mode_ == ContentMode::Rcdata
                            ? TokState::Rcdata
                            : (mode_ == ContentMode::ScriptData ? TokState::ScriptData
                                                                : TokState::Rawtext));
        temp_.clear();
        return Step::Continue;
      }
      const bool bonne = (e.name == appropriate_end_tag_);
      if (bonne && !eof && (ws(c) || c == '/' || c == '>')) {
        (void)in_.next();
        if (ws(c)) { state_ = TokState::BeforeAttributeName; return Step::Continue; }
        if (c == '/') { state_ = TokState::SelfClosingStartTag; return Step::Continue; }
        finish_tag();
        state_ = TokState::Data;
        return Step::Continue;
      }
      emit_literal("</" + temp_, tag_start_);
      current_.reset();
      state_ = (state_ == TokState::ScriptDataEscapedEndTagName)
                   ? TokState::ScriptDataEscaped
                   : (mode_ == ContentMode::Rcdata
                          ? TokState::Rcdata
                          : (mode_ == ContentMode::ScriptData ? TokState::ScriptData
                                                              : TokState::Rawtext));
      return Step::Continue;
    }

    // ------------------- <script> échappé, et le double échappement (6 états)
    case TokState::ScriptDataEscapeStart:
      if (!eof && c == '-') { (void)in_.next(); emit_literal("-", in_.pos() - 1);
                              state_ = TokState::ScriptDataEscapeStartDash;
                              return Step::Continue; }
      state_ = TokState::ScriptData;
      return Step::Continue;

    case TokState::ScriptDataEscapeStartDash:
      if (!eof && c == '-') { (void)in_.next(); emit_literal("-", in_.pos() - 1);
                              state_ = TokState::ScriptDataEscapedDashDash;
                              return Step::Continue; }
      state_ = TokState::ScriptData;
      return Step::Continue;

    case TokState::ScriptDataEscaped:
    case TokState::ScriptDataDoubleEscaped: {
      const bool dbl = (state_ == TokState::ScriptDataDoubleEscaped);
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next();
                      { CharacterToken t; t.ch = U'-'; emit(t); }
                      state_ = dbl ? TokState::ScriptDataDoubleEscapedDash
                                   : TokState::ScriptDataEscapedDash;
                      return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      if (dbl) { emit_literal("<", tag_start_);
                                 state_ = TokState::ScriptDataDoubleEscapedLessThanSign; }
                      else { state_ = TokState::ScriptDataEscapedLessThanSign; }
                      return Step::Continue; }
      return consume_char();
    }

    case TokState::ScriptDataEscapedDash:
    case TokState::ScriptDataEscapedDashDash:
    case TokState::ScriptDataDoubleEscapedDash:
    case TokState::ScriptDataDoubleEscapedDashDash: {
      const bool dbl = (state_ == TokState::ScriptDataDoubleEscapedDash ||
                        state_ == TokState::ScriptDataDoubleEscapedDashDash);
      const bool ddash = (state_ == TokState::ScriptDataEscapedDashDash ||
                          state_ == TokState::ScriptDataDoubleEscapedDashDash);
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next(); { CharacterToken t; t.ch = U'-'; emit(t); }
                      state_ = dbl ? TokState::ScriptDataDoubleEscapedDashDash
                                   : TokState::ScriptDataEscapedDashDash;
                      return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      if (dbl) { emit_literal("<", tag_start_);
                                 state_ = TokState::ScriptDataDoubleEscapedLessThanSign; }
                      else { state_ = TokState::ScriptDataEscapedLessThanSign; }
                      return Step::Continue; }
      if (ddash && c == '>') { (void)in_.next(); { CharacterToken t; t.ch = U'>'; emit(t); }
                               state_ = TokState::ScriptData; return Step::Continue; }
      {
        const Step st = consume_char();
        if (st != Step::Continue) return st;
      }
      state_ = dbl ? TokState::ScriptDataDoubleEscaped : TokState::ScriptDataEscaped;
      return Step::Continue;
    }

    case TokState::ScriptDataEscapedLessThanSign:
      if (!eof && c == '/') { (void)in_.next(); temp_.clear();
                              state_ = TokState::ScriptDataEscapedEndTagOpen;
                              return Step::Continue; }
      if (!eof && alpha(c)) { temp_.clear(); emit_literal("<", tag_start_);
                              state_ = TokState::ScriptDataDoubleEscapeStart;
                              return Step::Continue; }
      emit_literal("<", tag_start_);
      state_ = TokState::ScriptDataEscaped;
      return Step::Continue;

    case TokState::ScriptDataEscapedEndTagOpen:
      if (!eof && alpha(c)) { current_ = EndTagToken{};
                              state_ = TokState::ScriptDataEscapedEndTagName;
                              return Step::Continue; }
      emit_literal("</", tag_start_);
      state_ = TokState::ScriptDataEscaped;
      return Step::Continue;

    case TokState::ScriptDataDoubleEscapeStart:
    case TokState::ScriptDataDoubleEscapeEnd: {
      const bool debut = (state_ == TokState::ScriptDataDoubleEscapeStart);
      if (!eof && (ws(c) || c == '/' || c == '>')) {
        (void)in_.next();
        { CharacterToken t; t.ch = static_cast<char32_t>(c); emit(t); }
        const bool bascule = (temp_ == "script");
        state_ = debut ? (bascule ? TokState::ScriptDataDoubleEscaped
                                  : TokState::ScriptDataEscaped)
                       : (bascule ? TokState::ScriptDataEscaped
                                  : TokState::ScriptDataDoubleEscaped);
        return Step::Continue;
      }
      if (!eof && alnum(c)) { (void)in_.next(); temp_ += bas(c);
                              { CharacterToken t; t.ch = static_cast<char32_t>(c); emit(t); }
                              return Step::Continue; }
      state_ = debut ? TokState::ScriptDataEscaped : TokState::ScriptDataDoubleEscaped;
      return Step::Continue;
    }

    case TokState::ScriptDataDoubleEscapedLessThanSign:
      if (!eof && c == '/') { (void)in_.next(); temp_.clear();
                              { CharacterToken t; t.ch = U'/'; emit(t); }
                              state_ = TokState::ScriptDataDoubleEscapeEnd;
                              return Step::Continue; }
      state_ = TokState::ScriptDataDoubleEscaped;
      return Step::Continue;

    // ----------------------------------------------------------- attributs
    case TokState::BeforeAttributeName:
      if (eof || c == '/' || c == '>') { state_ = TokState::AfterAttributeName;
                                         return Step::Continue; }
      if (ws(c)) { (void)in_.next(); return Step::Continue; }
      if (c == '=') { (void)in_.next(); nouvel_attribut("=");
                      state_ = TokState::AttributeName;
                      return Step::Continue; }
      nouvel_attribut("");
      state_ = TokState::AttributeName;
      return Step::Continue;

    case TokState::AttributeName:
      if (eof || ws(c) || c == '/' || c == '>') { state_ = TokState::AfterAttributeName;
                                                  return Step::Continue; }
      (void)in_.next();
      if (c == '=') { state_ = TokState::BeforeAttributeValue; return Step::Continue; }
      if (c == 0) { attrs_[attr_index_].name += "\xEF\xBF\xBD"; return Step::Continue; }
      attrs_[attr_index_].name += bas(c);
      return Step::Continue;

    case TokState::AfterAttributeName:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); return Step::Continue; }
      if (c == '/') { (void)in_.next(); state_ = TokState::SelfClosingStartTag;
                      return Step::Continue; }
      if (c == '=') { (void)in_.next(); state_ = TokState::BeforeAttributeValue;
                      return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      nouvel_attribut("");
      state_ = TokState::AttributeName;
      return Step::Continue;

    case TokState::BeforeAttributeValue:
      if (!eof && ws(c)) { (void)in_.next(); return Step::Continue; }
      if (!eof && c == '"') { (void)in_.next(); state_ = TokState::AttributeValueDoubleQuoted;
                              return Step::Continue; }
      if (!eof && c == '\'') { (void)in_.next(); state_ = TokState::AttributeValueSingleQuoted;
                               return Step::Continue; }
      if (!eof && c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                              return Step::Continue; }
      state_ = TokState::AttributeValueUnquoted;
      return Step::Continue;

    case TokState::AttributeValueDoubleQuoted:
    case TokState::AttributeValueSingleQuoted:
    case TokState::AttributeValueUnquoted: {
      const char q = (state_ == TokState::AttributeValueDoubleQuoted) ? '"'
                   : (state_ == TokState::AttributeValueSingleQuoted) ? '\'' : '\0';
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (q != '\0' && c == q) { (void)in_.next(); state_ = TokState::AfterAttributeValueQuoted;
                                 return Step::Continue; }
      if (q == '\0' && ws(c)) { (void)in_.next(); state_ = TokState::BeforeAttributeName;
                                return Step::Continue; }
      if (q == '\0' && c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                                   return Step::Continue; }
      if (c == '&') { return_state_ = state_; state_ = TokState::CharacterReference;
                      char_ref_start_ = in_.pos(); temp_ = "&"; (void)in_.next();
                      return Step::Continue; }
      (void)in_.next();
      if (c == 0) { attrs_[attr_index_].value += "\xEF\xBF\xBD"; return Step::Continue; }
      attrs_[attr_index_].value += static_cast<char>(c);
      return Step::Continue;
    }

    case TokState::AfterAttributeValueQuoted:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); state_ = TokState::BeforeAttributeName;
                   return Step::Continue; }
      if (c == '/') { (void)in_.next(); state_ = TokState::SelfClosingStartTag;
                      return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      state_ = TokState::BeforeAttributeName;
      return Step::Continue;

    case TokState::SelfClosingStartTag:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '>') { (void)in_.next(); self_closing_ = true; finish_tag();
                      state_ = TokState::Data; return Step::Continue; }
      state_ = TokState::BeforeAttributeName;
      return Step::Continue;

    // ------------------------------------------------------- commentaires
    case TokState::MarkupDeclarationOpen: {
      // ⚠️ LES TROIS COMPARAISONS MULTI-OCTETS DU TOKENISEUR SONT ICI, ET
      // C'EST ICI QUE closed() DÉCIDE. Sans le -1 de match_ahead(), `<!--`
      // coupé entre deux tranches devient un commentaire bogué, et O1 le voit.
      const int tiret = match_ahead("--", false);
      if (tiret < 0) return Step::NeedInput;
      if (tiret == 1) { (void)in_.next(); (void)in_.next(); current_ = CommentToken{};
                        state_ = TokState::CommentStart; return Step::Continue; }
      const int dt = match_ahead("DOCTYPE", true);
      if (dt < 0) return Step::NeedInput;
      if (dt == 1) { for (int k = 0; k < 7; ++k) (void)in_.next();
                     state_ = TokState::Doctype; return Step::Continue; }
      // ⚠️ `<![CDATA[` N'A PAS D'ÉTAT ICI (décision 6) : il devient un
      // commentaire bogué, ce QUI EST LE COMPORTEMENT CORRECT hors espace de
      // noms étranger. Les trois états CdataSection* reviennent au J5a.
      current_ = CommentToken{};
      state_ = TokState::BogusComment;
      return Step::Continue;
    }

    case TokState::BogusComment:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (c == '>') { finish_tag(); state_ = TokState::Data; return Step::Continue; }
      std::get<CommentToken>(*current_).data += (c == 0) ? "\xEF\xBF\xBD"
                                                         : std::string(1, static_cast<char>(c));
      return Step::Continue;

    case TokState::CommentStart:
      if (!eof && c == '-') { (void)in_.next(); state_ = TokState::CommentStartDash;
                              return Step::Continue; }
      if (!eof && c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                              return Step::Continue; }
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentStartDash:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next(); state_ = TokState::CommentEnd; return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      std::get<CommentToken>(*current_).data += '-';
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::Comment:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (c == '<') { std::get<CommentToken>(*current_).data += '<';
                      state_ = TokState::CommentLessThanSign; return Step::Continue; }
      if (c == '-') { state_ = TokState::CommentEndDash; return Step::Continue; }
      std::get<CommentToken>(*current_).data += (c == 0) ? "\xEF\xBF\xBD"
                                                         : std::string(1, static_cast<char>(c));
      return Step::Continue;

    case TokState::CommentLessThanSign:
      if (!eof && c == '!') { (void)in_.next(); std::get<CommentToken>(*current_).data += '!';
                              state_ = TokState::CommentLessThanSignBang;
                              return Step::Continue; }
      if (!eof && c == '<') { (void)in_.next(); std::get<CommentToken>(*current_).data += '<';
                              return Step::Continue; }
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentLessThanSignBang:
      if (!eof && c == '-') { (void)in_.next();
                              state_ = TokState::CommentLessThanSignBangDash;
                              return Step::Continue; }
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentLessThanSignBangDash:
      if (!eof && c == '-') { (void)in_.next();
                              state_ = TokState::CommentLessThanSignBangDashDash;
                              return Step::Continue; }
      state_ = TokState::CommentEndDash;
      return Step::Continue;

    case TokState::CommentLessThanSignBangDashDash:
      state_ = TokState::CommentEnd;
      return Step::Continue;

    case TokState::CommentEndDash:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next(); state_ = TokState::CommentEnd; return Step::Continue; }
      std::get<CommentToken>(*current_).data += '-';
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentEnd:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      if (c == '!') { (void)in_.next(); state_ = TokState::CommentEndBang;
                      return Step::Continue; }
      if (c == '-') { (void)in_.next(); std::get<CommentToken>(*current_).data += '-';
                      return Step::Continue; }
      std::get<CommentToken>(*current_).data += "--";
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentEndBang:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next(); std::get<CommentToken>(*current_).data += "--!";
                      state_ = TokState::CommentEndDash; return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      std::get<CommentToken>(*current_).data += "--!";
      state_ = TokState::Comment;
      return Step::Continue;

    // ----------------------------------------------------------- DOCTYPE
    // LES SEPT TRANSITIONS QUI PRODUISENT public_id, system_id ET
    // force_quirks. Elles sont écrites MAINTENANT parce que ces trois champs
    // sont leur RÉSULTAT (§15.1, n° 11) : ne pas les poser, c'est ne pas
    // écrire ces transitions, et rien ne les redemandera au J4.
    case TokState::Doctype:
      if (eof) { current_ = DoctypeToken{};
                 std::get<DoctypeToken>(*current_).force_quirks = true;
                 finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); }
      state_ = TokState::BeforeDoctypeName;
      return Step::Continue;

    case TokState::BeforeDoctypeName:
      if (eof) { current_ = DoctypeToken{};
                 std::get<DoctypeToken>(*current_).force_quirks = true;
                 finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); return Step::Continue; }
      current_ = DoctypeToken{};
      if (c == '>') { (void)in_.next();
                      std::get<DoctypeToken>(*current_).force_quirks = true;
                      finish_tag(); state_ = TokState::Data; return Step::Continue; }
      state_ = TokState::DoctypeName;
      std::get<DoctypeToken>(*current_).has_name = true;
      return Step::Continue;

    case TokState::DoctypeName: {
      if (eof) { std::get<DoctypeToken>(*current_).force_quirks = true; finish_tag();
                 emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      DoctypeToken& d = std::get<DoctypeToken>(*current_);
      if (ws(c)) { state_ = TokState::AfterDoctypeName; return Step::Continue; }
      if (c == '>') { finish_tag(); state_ = TokState::Data; return Step::Continue; }
      if (c == 0) { d.name += "\xEF\xBF\xBD"; }
      else { d.name += bas(c); }
      return Step::Continue;
    }

    case TokState::AfterDoctypeName: {
      if (eof) { std::get<DoctypeToken>(*current_).force_quirks = true; finish_tag();
                 emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      const int pub = match_ahead("PUBLIC", true);
      if (pub < 0) return Step::NeedInput;
      if (pub == 1) { for (int k = 0; k < 6; ++k) (void)in_.next();
                      state_ = TokState::AfterDoctypePublicKeyword; return Step::Continue; }
      const int sys = match_ahead("SYSTEM", true);
      if (sys < 0) return Step::NeedInput;
      if (sys == 1) { for (int k = 0; k < 6; ++k) (void)in_.next();
                      state_ = TokState::AfterDoctypeSystemKeyword; return Step::Continue; }
      std::get<DoctypeToken>(*current_).force_quirks = true;
      state_ = TokState::BogusDoctype;
      return Step::Continue;
    }

    case TokState::AfterDoctypePublicKeyword:
    case TokState::BeforeDoctypePublicIdentifier:
    case TokState::AfterDoctypeSystemKeyword:
    case TokState::BeforeDoctypeSystemIdentifier: {
      const bool publique = (state_ == TokState::AfterDoctypePublicKeyword ||
                             state_ == TokState::BeforeDoctypePublicIdentifier);
      DoctypeToken& d = std::get<DoctypeToken>(*current_);
      if (eof) { d.force_quirks = true; finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next();
                   state_ = publique ? TokState::BeforeDoctypePublicIdentifier
                                     : TokState::BeforeDoctypeSystemIdentifier;
                   return Step::Continue; }
      if (c == '"' || c == '\'') {
        (void)in_.next();
        if (publique) { d.has_public_id = true;
                        state_ = (c == '"') ? TokState::DoctypePublicIdentifierDoubleQuoted
                                            : TokState::DoctypePublicIdentifierSingleQuoted; }
        else { d.has_system_id = true;
               state_ = (c == '"') ? TokState::DoctypeSystemIdentifierDoubleQuoted
                                   : TokState::DoctypeSystemIdentifierSingleQuoted; }
        return Step::Continue;
      }
      if (c == '>') { (void)in_.next(); d.force_quirks = true; finish_tag();
                      state_ = TokState::Data; return Step::Continue; }
      d.force_quirks = true;
      state_ = TokState::BogusDoctype;
      return Step::Continue;
    }

    case TokState::DoctypePublicIdentifierDoubleQuoted:
    case TokState::DoctypePublicIdentifierSingleQuoted:
    case TokState::DoctypeSystemIdentifierDoubleQuoted:
    case TokState::DoctypeSystemIdentifierSingleQuoted: {
      const bool publique = (state_ == TokState::DoctypePublicIdentifierDoubleQuoted ||
                             state_ == TokState::DoctypePublicIdentifierSingleQuoted);
      const char q = (state_ == TokState::DoctypePublicIdentifierDoubleQuoted ||
                      state_ == TokState::DoctypeSystemIdentifierDoubleQuoted) ? '"' : '\'';
      DoctypeToken& d = std::get<DoctypeToken>(*current_);
      if (eof) { d.force_quirks = true; finish_tag(); emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (c == q) { state_ = publique ? TokState::AfterDoctypePublicIdentifier
                                      : TokState::AfterDoctypeSystemIdentifier;
                    return Step::Continue; }
      if (c == '>') { d.force_quirks = true; finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      std::string& cible = publique ? d.public_id : d.system_id;
      cible += (c == 0) ? "\xEF\xBF\xBD" : std::string(1, static_cast<char>(c));
      return Step::Continue;
    }

    case TokState::AfterDoctypePublicIdentifier:
    case TokState::BetweenDoctypePublicAndSystemIdentifiers:
    case TokState::AfterDoctypeSystemIdentifier: {
      DoctypeToken& d = std::get<DoctypeToken>(*current_);
      if (eof) { d.force_quirks = true; finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next();
                   if (state_ == TokState::AfterDoctypePublicIdentifier) {
                     state_ = TokState::BetweenDoctypePublicAndSystemIdentifiers;
                   }
                   return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      if (state_ != TokState::AfterDoctypeSystemIdentifier && (c == '"' || c == '\'')) {
        (void)in_.next();
        d.has_system_id = true;
        state_ = (c == '"') ? TokState::DoctypeSystemIdentifierDoubleQuoted
                            : TokState::DoctypeSystemIdentifierSingleQuoted;
        return Step::Continue;
      }
      if (state_ != TokState::AfterDoctypeSystemIdentifier) d.force_quirks = true;
      state_ = TokState::BogusDoctype;
      return Step::Continue;
    }

    case TokState::BogusDoctype:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (c == '>') { finish_tag(); state_ = TokState::Data; return Step::Continue; }
      return Step::Continue;

    // ------------------------------------------ références de caractères
    case TokState::CharacterReference:
      if (!eof && alnum(c)) { state_ = TokState::NamedCharacterReference;
                              return Step::Continue; }
      if (!eof && c == '#') { (void)in_.next(); temp_ += '#'; char_ref_code_ = 0;
                              state_ = TokState::NumericCharacterReference;
                              return Step::Continue; }
      if (in_attribute_return_state()) attr_value() += temp_;
      else emit_literal(temp_, char_ref_start_);
      temp_.clear();
      state_ = return_state_;
      return Step::Continue;

    case TokState::NamedCharacterReference: {
      // LA RÈGLE DU PLUS LONG PRÉFIXE. `&notit;` rend « ¬it; » -- la référence
      // `&not` SANS point-virgule gagne, et c'est la norme. Un tokeniseur qui
      // exige le point-virgule casse des pages réelles ; un qui l'ignore casse
      // `&lang;` vs `&lang`. LES DEUX, et ce sont deux cas.
      const std::string_view nom(temp_.data() + 1, temp_.size() - 1);
      if (!eof && (alnum(c) || c == ';') && nom.size() < entities::kMaxNameBytes) {
        std::string essai(nom);
        essai += static_cast<char>(c);
        if (entities::has_prefix(essai)) { (void)in_.next(); temp_ += static_cast<char>(c);
                                           return Step::Continue; }
      } else if (!eof && (alnum(c) || c == ';')) {
        // nom déjà au maximum : plus aucune entrée ne peut être plus longue
      } else if (eof && !in_.closed()) {
        return Step::NeedInput;
      }
      // Le plus long préfixe RÉELLEMENT présent dans la table.
      size_t garde = 0;
      const entities::Entry* trouve = nullptr;
      for (size_t k = 1; k <= nom.size(); ++k) {
        if (const entities::Entry* e = entities::find(nom.substr(0, k))) { trouve = e; garde = k; }
      }
      if (trouve == nullptr) { state_ = TokState::AmbiguousAmpersand; return Step::Continue; }
      const size_t consomme = 1 + garde;                    // '&' + le nom retenu
      const std::string queue = temp_.substr(consomme);     // ce qui dépasse
      if (in_attribute_return_state()) {
        // ⚠️ LA SEULE DIFFÉRENCE DE LA NORME ENTRE TEXTE ET ATTRIBUT, et elle
        // existe pour les URL héritées : sans point-virgule, si le caractère
        // suivant est `=` ou un alphanumérique, la référence N'EST PAS résolue.
        const bool avec_pv = (temp_[consomme - 1] == ';');
        const int suivant = queue.empty() ? in_.peek() : static_cast<unsigned char>(queue[0]);
        if (!avec_pv && suivant >= 0 && (suivant == '=' || alnum(suivant))) {
          attr_value() += temp_;
        } else {
          // ⚠️ encode_utf8() (common/utf8.hpp), REPRIS et non dupliqué : ce
          // dépôt écrit déjà un encodeur UTF-8 partagé (render/diff.cpp et
          // web/html/tree_builder.cpp l'utilisent tous deux) ; en écrire une
          // seconde copie ici serait exactement le défaut de duplication que
          // ce fichier évite ailleurs (windows1252_high(), appelée et non
          // recopiée, plus bas dans NumericCharacterReferenceEnd).
          std::string u = encode_utf8(trouve->a);
          if (trouve->b != 0) u += encode_utf8(trouve->b);
          attr_value() += u + queue;
        }
      } else {
        emit_resolved(trouve->a, trouve->b, char_ref_start_ + consomme);
        if (!queue.empty()) emit_literal(queue, char_ref_start_ + consomme);
      }
      temp_.clear();
      state_ = return_state_;
      return Step::Continue;
    }

    case TokState::AmbiguousAmpersand: {
      // ⚠️ EN TEXTE, ON ÉMET AU FUR ET À MESURE -- ET C'EST LA NORME, PAS UNE
      // OPTIMISATION. L'état *ambiguous ampersand* du WHATWG « emits the
      // current input character as a character token » à chaque octet
      // consommé ; cette rédaction-ci les accumulait dans `temp_` pour les
      // rendre d'un seul `emit_literal()` à la sortie. Le flux de jetons est
      // le même ; la MÉMOIRE ne l'est pas. `sizeof(html::Token)` vaut 128
      // octets (variant à six alternatives, DoctypeToken et ses trois
      // std::string) et `emit_literal()` pousse UN Token PAR OCTET dans
      // `out_` AVANT que `next()` n'en rende un seul : mesuré par la revue
      // finale, `&` suivi de 4 Mo d'alphanumériques faisait **+401 Mo de
      // RSS**, contre `RLIMIT_AS` = 2 Gio (spawn.cpp) -- une amplification de
      // ~128x sur le SEUL tampon de la chaîne qui n'avait pas de plafond à
      // lui. En émettant au fil de la consommation, `out_` ne porte jamais
      // plus d'un jeton et `temp_` reste vide.
      // ⚠️ EN ATTRIBUT, `temp_` RESTE : sa destination est `attr_value()`,
      // une chaîne, pas la file de jetons -- une chaîne de N octets, pas
      // 128 N.
      const bool en_attribut = in_attribute_return_state();
      if (!en_attribut && !temp_.empty()) {
        emit_literal(temp_, char_ref_start_);
        temp_.clear();
      }
      if (!eof && (alnum(c) || c == ';')) {
        (void)in_.next();
        if (en_attribut) {
          temp_ += static_cast<char>(c);
          if (c == ';') { attr_value() += temp_; temp_.clear(); state_ = return_state_; }
          return Step::Continue;
        }
        const char octet = static_cast<char>(c);
        emit_literal(std::string_view(&octet, 1), in_.pos() - 1);
        if (c == ';') { state_ = return_state_; }
        return Step::Continue;
      }
      if (en_attribut) attr_value() += temp_;
      temp_.clear();
      state_ = return_state_;
      return Step::Continue;
    }

    case TokState::NumericCharacterReference:
      if (!eof && (c == 'x' || c == 'X')) { (void)in_.next(); temp_ += static_cast<char>(c);
                                            state_ = TokState::HexadecimalCharacterReferenceStart;
                                            return Step::Continue; }
      state_ = TokState::DecimalCharacterReferenceStart;
      return Step::Continue;

    case TokState::HexadecimalCharacterReferenceStart:
    case TokState::DecimalCharacterReferenceStart: {
      const bool hex = (state_ == TokState::HexadecimalCharacterReferenceStart);
      const bool chiffre = !eof && (hex ? std::isxdigit(c) != 0 : (c >= '0' && c <= '9'));
      if (chiffre) { state_ = hex ? TokState::HexadecimalCharacterReference
                                  : TokState::DecimalCharacterReference;
                     return Step::Continue; }
      if (in_attribute_return_state()) attr_value() += temp_;
      else emit_literal(temp_, char_ref_start_);
      temp_.clear();
      state_ = return_state_;
      return Step::Continue;
    }

    case TokState::HexadecimalCharacterReference:
    case TokState::DecimalCharacterReference: {
      const bool hex = (state_ == TokState::HexadecimalCharacterReference);
      if (!eof) {
        const bool chiffre = hex ? std::isxdigit(c) != 0 : (c >= '0' && c <= '9');
        if (chiffre) {
          (void)in_.next();
          temp_ += static_cast<char>(c);
          const char32_t v = static_cast<char32_t>(
              (c >= '0' && c <= '9') ? c - '0' : (bas(c) - 'a' + 10));
          // BORNÉ : au-delà de 0x110000 la valeur est de toute façon remplacée,
          // et laisser un uint32 déborder ferait dépendre le résultat de l'UB.
          if (char_ref_code_ < 0x200000) char_ref_code_ = char_ref_code_ * (hex ? 16 : 10) + v;
          return Step::Continue;
        }
        if (c == ';') { (void)in_.next(); temp_ += ';'; }
      }
      state_ = TokState::NumericCharacterReferenceEnd;
      return Step::Continue;
    }

    case TokState::NumericCharacterReferenceEnd: {
      char32_t cp = char_ref_code_;
      if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        cp = kFffd;
      } else if (cp >= 0x80 && cp <= 0x9F) {
        // ⚠️ LA MÊME TABLE QUE web/text, APPELÉE ET NON RECOPIÉE. La norme HTML
        // exige exactement le remplacement de windows-1252 pour la plage C1 :
        // `&#128;` rend U+20AC. Deux tables auraient divergé, et rien ne
        // l'aurait signalé -- l'arête web/html -> web/text est autorisée (§4.2).
        cp = text::windows1252_high(static_cast<uint8_t>(cp));
      }
      const size_t fin = in_.pos();
      if (in_attribute_return_state()) {
        attr_value() += encode_utf8(cp);
      } else {
        emit_resolved(cp, 0, fin);
      }
      temp_.clear();
      char_ref_code_ = 0;
      state_ = return_state_;
      return Step::Continue;
    }
  }
  return Step::Continue;   // -Wswitch garantit que toutes les branches sont là
}

}  // namespace sshos::web::html
