#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"

namespace sshos::web::html {

struct Attribute {
  std::string name, value;  // nom minuscule, dédupliqué (le PREMIER gagne)
};

// TOUT JETON PORTE SON ÉTENDUE SOURCE [offset, end), EN OCTETS DU FLUX DÉCODÉ.
// Ce n'est pas de la décoration : c'est l'oracle de partition (O3), et c'est ce
// que la liste d'affichage recopie dans Segment::col_source.
struct StartTagToken {
  std::string name;
  std::vector<Attribute> attrs;
  bool self_closing = false;
  size_t offset = 0, end = 0;
};
struct EndTagToken {
  std::string name;
  size_t offset = 0, end = 0;
};

// LES SEPT TRANSITIONS DE RÉCUPÉRATION DU DOCTYPE PRODUISENT CES CHAMPS
// (§15.1, n° 11) : public_id/system_id/force_quirks sont VÉRIFIÉS SANS ÊTRE
// LUS ici -- leur lecteur de production est le mode quirks de la cascade, au
// J4 -- mais ne pas les poser, c'est ne pas écrire les sept transitions qui
// les produisent, et rien ne les redemandera au J4.
struct DoctypeToken {
  std::string name, public_id, system_id;
  bool has_name = false, has_public_id = false, has_system_id = false;
  bool force_quirks = false;
  size_t offset = 0, end = 0;
};
struct CommentToken {
  std::string data;
  size_t offset = 0, end = 0;
};

// UN POINT DE CODE PAR JETON, comme le dit le WHATWG, JAMAIS une plage. Une
// plage rendrait le flux SENSIBLE AU DÉCOUPAGE des append() et tuerait
// l'oracle d'ordonnancement (O1), le plus précieux des cinq. La fusion en
// nœuds Text appartient au constructeur d'arbre (Mutation::append_data).
struct CharacterToken {
  char32_t ch = 0;
  size_t offset = 0, end = 0;
};
struct EofToken {
  size_t offset = 0, end = 0;
};

// ⚠️ LES JETONS POSSÈDENT LEURS CHAÎNES (std::string), JAMAIS un string_view
// dans buf_ : append() réalloue, et compact() déplace (tâche 4). C'est le
// prix explicite de la réentrance, payé une fois ici plutôt que débogué au J3
// sous ASan.
//
// ⚠️ SIX ALTERNATIVES DÉSORMAIS -- QUATRE À LA TÂCHE 2. DoctypeToken et
// CommentToken arrivent avec leurs sept/quatorze transitions de récupération.
// Les ajouter a fait échouer la compilation de chaque std::visit exhaustif
// déjà écrit sur ce variant (garde du compilateur) : `oracles::flatten()`
// (tests/html_oracles.hpp) était de ceux-là et a été complété dans le même
// commit que ce fichier. `TreeBuilder::accept()` (tâche 6) est DÉSORMAIS lui
// aussi un std::visit exhaustif -- `on(const DoctypeToken&)` et `on(const
// CommentToken&)` sont écrits -- donc ajouter une SEPTIÈME alternative sans
// les traiter ne compile plus, chez les deux std::visit à la fois.
using Token = std::variant<DoctypeToken, StartTagToken, EndTagToken, CommentToken, CharacterToken,
                            EofToken>;

// LES CINQ MODES DE CONTENU DE LA NORME (« tokenizer state » au sens large :
// Data/RCDATA/RAWTEXT/ScriptData/PLAINTEXT). Posés par le CONSTRUCTEUR
// D'ARBRE, jamais devinés par le tokeniseur -- voir set_content_mode().
enum class ContentMode : uint8_t { Data, Rcdata, Rawtext, ScriptData, Plaintext };

// LES ÉTATS DE LA SECTION *Tokenization* DE LA NORME, NOMMÉS UN PAR UN, dans un
// MEMBRE `uint8_t` -- JAMAIS une position dans une fonction récursive. C'est
// cette phrase-là qui EST la suspendabilité : tout ce que le tokeniseur sait vit
// dans les membres de cette classe, rien ne vit dans la pile d'appel.
//
// ⚠️ QUATRE-VINGTS DANS LA NORME, SOIXANTE-DIX-SEPT ICI. Les trois états
// CdataSection, CdataSectionBracket et CdataSectionEnd sont COUPÉS (décision 6
// de l'utilisateur). La norme n'y entre QUE si « le nœud courant ajusté est dans
// un espace de noms étranger » : sans SVG ni MathML la condition est
// inatteignable, `<![CDATA[` devient un commentaire bogué -- ce qui est le
// comportement CORRECT -- et aucun fuzzing ne les couvrirait jamais. Ils
// reviennent AVEC le contenu étranger, au J5a. Ce tokeniseur est donc « WHATWG
// complet SAUF ces trois états », et cette phrase doit rester ici : sans elle,
// le fichier laisse croire à une conformité totale.
//
// ⚠️ ET LE CANAL DES ~60 CODES D'ERREUR WHATWG N'EXISTE PAS, délibérément : à la
// fois de la surface morte (aucun jalon ne les lit) et un défaut de ressource
// (un std::vector<ParseError> non borné dans le corps chaud, sur une page
// hostile). C'est aussi ce que « WHATWG complet » veut dire ici.
enum class TokState : uint8_t {
  Data, Rcdata, Rawtext, ScriptData, Plaintext,
  TagOpen, EndTagOpen, TagName,
  RcdataLessThanSign, RcdataEndTagOpen, RcdataEndTagName,
  RawtextLessThanSign, RawtextEndTagOpen, RawtextEndTagName,
  ScriptDataLessThanSign, ScriptDataEndTagOpen, ScriptDataEndTagName,
  ScriptDataEscapeStart, ScriptDataEscapeStartDash,
  ScriptDataEscaped, ScriptDataEscapedDash, ScriptDataEscapedDashDash,
  ScriptDataEscapedLessThanSign, ScriptDataEscapedEndTagOpen, ScriptDataEscapedEndTagName,
  ScriptDataDoubleEscapeStart, ScriptDataDoubleEscaped, ScriptDataDoubleEscapedDash,
  ScriptDataDoubleEscapedDashDash, ScriptDataDoubleEscapedLessThanSign,
  ScriptDataDoubleEscapeEnd,
  BeforeAttributeName, AttributeName, AfterAttributeName, BeforeAttributeValue,
  AttributeValueDoubleQuoted, AttributeValueSingleQuoted, AttributeValueUnquoted,
  AfterAttributeValueQuoted, SelfClosingStartTag,
  BogusComment, MarkupDeclarationOpen,
  CommentStart, CommentStartDash, Comment,
  CommentLessThanSign, CommentLessThanSignBang, CommentLessThanSignBangDash,
  CommentLessThanSignBangDashDash, CommentEndDash, CommentEnd, CommentEndBang,
  Doctype, BeforeDoctypeName, DoctypeName, AfterDoctypeName,
  AfterDoctypePublicKeyword, BeforeDoctypePublicIdentifier,
  DoctypePublicIdentifierDoubleQuoted, DoctypePublicIdentifierSingleQuoted,
  AfterDoctypePublicIdentifier, BetweenDoctypePublicAndSystemIdentifiers,
  AfterDoctypeSystemKeyword, BeforeDoctypeSystemIdentifier,
  DoctypeSystemIdentifierDoubleQuoted, DoctypeSystemIdentifierSingleQuoted,
  AfterDoctypeSystemIdentifier, BogusDoctype,
  CharacterReference, NamedCharacterReference, AmbiguousAmpersand,
  NumericCharacterReference, HexadecimalCharacterReferenceStart,
  DecimalCharacterReferenceStart, HexadecimalCharacterReference,
  DecimalCharacterReference, NumericCharacterReferenceEnd,
};
// LE GARDE DU COMPILATEUR SUR LE COMPTE. Ajouter un état sans revenir ici ne
// compile pas ; en retirer un non plus. C'est la seule forme exécutable de la
// phrase « soixante-dix-sept, et pas quatre-vingts ».
static_assert(static_cast<size_t>(TokState::NumericCharacterReferenceEnd) + 1 == 77,
              "77 etats : 80 dans la norme, moins les trois CdataSection* (decision 6)");

// POURQUOI next() A RENDU LA MAIN. enum class + -Wswitch -Werror : ajouter une
// raison sans la traiter chez l'appelant ne compile pas.
//
// QUATRE VALEURS, ET PAS CINQ : un `Suspended` a été écrit puis RETIRÉ. Dans
// une machine à TIRER, c'est l'APPELANT qui cesse de tirer ; une valeur « je
// me suis suspendu » n'aurait aucun producteur, ni au J2 ni au J3.
enum class Yield : uint8_t {
  Token,        // `out` porte un jeton ; rappeler next() tout de suite
  NeedInput,    // flux épuisé et PAS clos ; append() puis rappeler
  Interrupted,  // Interrupt::stopped() ; L'ÉTAT RESTE REPRENABLE, TEL QUEL
  Done,         // l'EofToken a été rendu ; next() rendra Done à jamais
};

class Tokenizer {
 public:
  explicit Tokenizer(InputStream& in) : in_(in) {}

  // TIRE LE PROCHAIN JETON.
  //
  // ⚠️ `Interrupt` EST CONSULTÉE UNE FOIS PAR OCTET CONSOMMÉ, EN UN SEUL
  // ENDROIT (step()) -- pas une fois par JETON ÉMIS. Trois familles d'états
  // pourront avaler 8 Mio sans produire un seul jeton (RAWTEXT/ScriptData,
  // Comment, BogusComment) ; un poll() par jeton ne les couvrirait pas du tout.
  // Interrupt::poll() ne consulte qu'un passage sur kPollInterval (= 256), donc
  // le grain de l'octet est GRATUIT -- c'est la transposition exacte du grain
  // du GLYPHE de wrap_line() (page.cpp, ruling T7-R3 du J1).
  [[nodiscard]] Yield next(Token& out, Interrupt& in);

  // POSÉ PAR LE CONSTRUCTEUR D'ARBRE, jamais deviné ici -- c'est le WHATWG qui
  // l'exige, et c'est ce qui rend les deux modules séparables : le tokeniseur
  // ne connaît PAS la liste des éléments RCDATA/RAWTEXT/ScriptData.
  //
  // SON APPELANT DE PRODUCTION EST BRANCHÉ (tâche 6) : `HtmlParser::pump()`
  // l'appelle sur `TreeBuilder::Action::SwitchTokenizer`, quand
  // `<style>`/`<xmp>` (RAWTEXT), `<title>`/`<textarea>` (RCDATA),
  // `<script>` (ScriptData) ou `<plaintext>` (Plaintext) sont reconnus par le
  // constructeur d'arbre.
  void set_content_mode(ContentMode m, std::string_view appropriate_end_tag);

  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR, et la
  // convention du dépôt est massive. Le second passage de balayage.py signale
  // une API `_for_tests` que plus aucun test n'appelle ; un `state()` nu aurait
  // échappé aux DEUX passages, comme vt::Parser::state() y échappe aujourd'hui.
  [[nodiscard]] TokState state_for_tests() const;

 private:
  enum class Step : uint8_t { Continue, NeedInput, Interrupted };
  [[nodiscard]] Step step(Interrupt& in);
  // -1 = INDÉCIDABLE (il faut plus d'octets ET le flux n'est pas clos), 0 = non,
  // 1 = oui. ⚠️ C'EST LE SEUL ENDROIT OÙ closed() EST CONSULTÉ, et c'est ce qui
  // ferme LE défaut classique d'un tokeniseur reprenable : `<!DOCTYPE`, `<!--`
  // et `</scr`+`ipt>` à cheval sur deux tranches.
  [[nodiscard]] int match_ahead(std::string_view s, bool sans_casse) const;
  // DÉCODE ET ÉMET UN SEUL CARACTÈRE, POTENTIELLEMENT MULTI-OCTETS, POUR LES
  // ÉTATS QUI AVALENT DU TEXTE TEL QUEL (Data/RCDATA/RAWTEXT/ScriptData/
  // Plaintext et les deux variantes « escaped »). ⚠️ CE N'EST PAS UN 78e ÉTAT
  // DÉGUISÉ : la norme WHATWG raisonne déjà sur des POINTS DE CODE, jamais sur
  // les octets UTF-8 de ce flux (§7.6 : le flux est DÉJÀ DÉCODÉ) -- c'est un
  // détail d'encodage commun à onze branches du switch, factorisé pour ne pas
  // le récrire onze fois. Rend NeedInput SANS RIEN CONSOMMER si la séquence
  // est coupée par une frontière de tranche et que le flux n'est pas clos --
  // même garde que match_ahead().
  [[nodiscard]] Step consume_char();
  void emit(Token t);
  void emit_literal(std::string_view s, size_t depuis);
  void emit_resolved(char32_t a, char32_t b, size_t debut, size_t fin);
  void finish_tag();
  void nouvel_attribut(std::string nom);
  [[nodiscard]] bool in_attribute_return_state() const;
  [[nodiscard]] std::string& attr_value();

 public:
  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR, ET IL EXISTE
  // POUR UNE RAISON PRÉCISE : sans lui, la borne de la file de jetons n'a
  // AUCUNE propriété observable, et le correctif d'amplification
  // d'`emit_literal()` (voir tokenizer.cpp, états *EndTagName et
  // AmbiguousAmpersand) ne serait discriminé que par une mesure de RSS --
  // c'est-à-dire par une horloge déguisée, hors de portée d'un `CHECK`.
  // Il compte le MAXIMUM d'éléments qu'`out_` ait jamais portés en même
  // temps. Cas : web_html_tokenizer_never_queues_the_whole_document.
  [[nodiscard]] size_t max_queued_tokens_for_tests() const { return max_out_; }

 private:

  // LE PLAFOND D'ATTRIBUTS PAR BALISE -- UNE BORNE DE COÛT, MESURÉE.
  //
  // ⚠️ CE QU'IL BORNE. La déduplication de `finish_tag()` est désormais en
  // O(N) (ensemble de vues, deux passes), mais `Mutation::set_attr()` --
  // appelée une fois par attribut par `TreeBuilder::on(StartTagToken)` --
  // balaie les attributs DÉJÀ POSÉS pour trouver un homonyme : N attributs
  // distincts sur UN élément y coûtent N²/2 comparaisons, quelle que soit la
  // rapidité du tokeniseur. C'est la MOITIÉ JUMELLE du déni de service
  // mesuré par la revue finale (`<a x0 … x39999>`, 273 Ko, 9 742 ms) : la
  // corriger d'un seul côté n'aurait rien corrigé du tout.
  //
  // ⚠️ CE QU'IL COÛTE, ET C'EST UN ÉCART ASSUMÉ : au-delà de 256 attributs sur
  // une MÊME balise, les suivants sont ANALYSÉS (la syntaxe reste suivie, le
  // `>` final est trouvé au bon endroit) mais JETÉS. La norme WHATWG ne fixe
  // aucune borne ; tous les navigateurs réels en fixent une. Aucun élément
  // d'une page réelle n'approche 256 -- le maximum du corpus html5lib de ce
  // dépôt est 3.
  static constexpr size_t kMaxAttributs = 256;

  InputStream& in_;
  TokState state_ = TokState::Data;
  TokState return_state_ = TokState::Data;   // références de caractères
  ContentMode mode_ = ContentMode::Data;
  std::string appropriate_end_tag_;
  std::string temp_;                          // le « temporary buffer » de la norme
  std::optional<Token> current_;              // LE JETON PARTIEL, entre deux appels
  size_t token_offset_ = 0;                   // décalage du prochain jeton à naître
  size_t tag_start_ = 0;                      // décalage du '<' courant
  size_t char_ref_start_ = 0;                 // décalage du '&' courant
  char32_t char_ref_code_ = 0;
  // ⚠️ TROIS MEMBRES QUE LA SPEC WHATWG N'ÉNUMÈRE PAS, ET LEUR RAISON.
  //  - `out_` : « flush code points consumed as a character reference » émet N
  //    jetons d'un coup, et un index dans temp_ serait un 78e état déguisé.
  //  - `attrs_`/`self_closing_` : les états d'attributs sont PARTAGÉS entre
  //    balise ouvrante et fermante, mais EndTagToken::attrs et ::self_closing
  //    sont COUPÉS (§15.2, « aucun jalon ne les lit, la norme les jette »). Il
  //    faut donc les garer quelque part avant de les jeter.
  std::deque<Token> out_;
  size_t max_out_ = 0;                        // voir max_queued_tokens_for_tests()
  std::vector<Attribute> attrs_;
  size_t attr_index_ = 0;                     // INDEX, jamais un pointeur : le
  bool self_closing_ = false;                 // vector réalloue sous ASan
  bool done_ = false;
};

}  // namespace sshos::web::html
