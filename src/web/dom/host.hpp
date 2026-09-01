// src/web/dom/host.hpp -- LE PROTOCOLE D'OBJET HÔTE (tâche 10, §13 du maître).
//
// LA COUTURE OÙ LES TROIS PRÉCÉDENTES SE REJOIGNENT : `DomHost` est le pont
// que web/bind (J3) posera entre un moteur JavaScript et le DOM, SANS QUE CE
// FICHIER NE SACHE RIEN DE JAVASCRIPT -- `web/js` n'existe pas et ne doit pas
// être esquissé ici. `HostObject` est l'interface abstraite qu'un futur pont
// implémenterait pour n'importe quel objet hôte (pas seulement le DOM) ;
// `DomHost` en est la SEULE implémentation du J2.
//
// ⚠️ AUCUN GARDE DU COMPILATEUR NE COUVRE LES CINQ VIRTUELLES DE `HostObject`.
// Ce sont des virtuelles : leur adresse vit dans la vtable de `DomHost` même
// si personne ne les appelle, donc ni `-Wunused` ni `tools/atteignabilite.py`
// (qui lit ce que l'éditeur de liens jette, pas ce qu'une vtable référence)
// ne les verraient orphelines. LEUR SEUL FILET EST L'ORACLE O5 --
// `tests/test_web_host.cpp` -- QUI VÉRIFIE UNE ÉQUIVALENCE, PAS UNE
// PRÉSENCE : pour tout nom ANNONCÉ par `property_names()`/`method_names()`,
// le verbe correspondant rend `Ok` ; pour tout nom NON annoncé, tiré au
// hasard depuis une graine écrite en dur, il rend `NoSuchProperty`.
//
// ⚠️ LE `WriteHook` NOMME `dom::WriteOutcome`, PAS `html::WriteOutcome`.
// `write_outcome.hpp` (tâche 4) est un en-tête FEUILLE posé sous web/dom
// exactement pour cette raison : `web/dom -> web/html` est l'arête que
// `tools/couches.py --strict` interdit, et un `std::function` qui nommerait
// un type de web/html la creuserait quand même, malgré la couture. Nommer
// `dom::WriteOutcome` depuis ICI ne coûte rien : web/dom se nomme lui-même.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "web/dom/document.hpp"
#include "web/dom/node.hpp"
#include "web/dom/write_outcome.hpp"

namespace sshos::web::dom {

// `undefined` et `null` DE JAVASCRIPT, PORTÉS ICI PARCE QU'UN OBJET HÔTE DOIT
// POUVOIR LES RENDRE SANS CONNAÎTRE JAVASCRIPT : `firstChild` d'un nœud sans
// enfant rend `HostNull`, `appendChild` sans valeur de retour utile rend
// `HostUndefined`. Deux structures vides plutôt que deux valeurs d'un même
// type : un `std::monostate` unique ne permettrait pas au variant de les
// distinguer l'une de l'autre.
struct HostUndefined { bool operator==(const HostUndefined&) const = default; };
struct HostNull      { bool operator==(const HostNull&) const = default; };

// LES SIX FORMES QU'UNE VALEUR ÉCHANGÉE AVEC L'HÔTE PEUT PRENDRE. `NodeId`
// EST DANS LE VARIANT : c'est ce qui permet à `appendChild(fils)` de recevoir
// une poignée et à `firstChild` d'en rendre une, sans jamais exposer de
// pointeur à l'hôte -- une poignée périmée reste détectable (§8.1, `gen`),
// un pointeur périmé ne l'est pas.
using HostValue = std::variant<HostUndefined, HostNull, bool, double, std::string, NodeId>;

// ⚠️ CHECK_EQ NE COMPILE PAS SUR CE TYPE (décision transverse n° 1 du plan) :
// le show<T> générique du harnais fait `os << v`, et un enum class n'a pas
// d'operator<<. Les cas écrivent CHECK(a == b).
enum class HostStatus : uint8_t {
  Ok,
  NoSuchProperty,  // nom NON annoncé -- jamais une valeur par défaut inventée
  NotWritable,     // nom annoncé, lisible, mais sans écrivain (ex. nodeName)
  StaleHandle,      // poignée morte -- gen discordante ou index hors bornes
  WrongType,       // arité ou type d'argument qui ne correspond pas au verbe
  Throws,          // l'équivalent d'une exception DOM -- jamais un silence
};

// L'INTERFACE ABSTRAITE D'UN OBJET HÔTE, AU SENS DE JAVASCRIPT : UN OBJET
// DONT LES PROPRIÉTÉS ET LES MÉTHODES SONT DÉFINIES PAR L'HÔTE (ici, le
// moteur C++) PLUTÔT QUE PAR DU CODE JAVASCRIPT. `web/bind`, au J3, posera un
// pont qui implémente ce contrat pour chaque interface DOM exposée ; `DomHost`
// en est la SEULE implémentation du J2, réservée à `Document` et ses nœuds.
class HostObject {
 public:
  virtual ~HostObject() = default;

  // LES DEUX SENS D'O5 REPOSENT SUR CES CINQ VERBES : property_names()/
  // method_names() ANNONCENT, get_property()/set_property()/call_method()
  // RÉPONDENT. Un nom annoncé doit répondre Ok (ou NotWritable pour
  // set_property) ; un nom non annoncé doit répondre NoSuchProperty. C'est
  // l'équivalence que le fichier de test appelle « O5 ».
  [[nodiscard]] virtual HostStatus get_property(NodeId self, std::string_view name,
                                                HostValue& out) const = 0;
  [[nodiscard]] virtual HostStatus set_property(NodeId self, std::string_view name,
                                                const HostValue& v) = 0;
  [[nodiscard]] virtual HostStatus call_method(NodeId self, std::string_view name,
                                               const std::vector<HostValue>& args,
                                               HostValue& out) = 0;
  [[nodiscard]] virtual std::vector<std::string> property_names(NodeId self) const = 0;
  [[nodiscard]] virtual std::vector<std::string> method_names(NodeId self) const = 0;
};

// LE PONT ENTRE UN `Document` (via SA PORTE UNIQUE, `Mutation`) ET UN HÔTE
// QUI NE CONNAÎT NI L'UN NI L'AUTRE. `final` : rien ne dérive de `DomHost`
// au J2, et le déclarer ferme la porte à un lecteur qui se demanderait si un
// second pont DOM existe quelque part.
// ⚠️ ORPHELINE DÉCLARÉE N° 4 DU §15.1 -- ET C'EST LA PLUS GROSSE DU JALON :
// PAS UNE MÉTHODE, UNE CLASSE ENTIÈRE. `DomHost` n'a AUCUN CONSTRUCTEUR DE
// PRODUCTION. Rien, dans `src/`, n'écrit `DomHost h(doc)` : ses seuls
// constructeurs vivent dans `tests/test_web_host.cpp` et
// `tests/test_web_reentrance.cpp`. Les cinq virtuelles, `set_write_hook()` et
// le constructeur lui-même sont donc morts EN BLOC. Son appelant de
// production est `web/bind` -> `js::Interpreter`, au J3 : c'est la raison même
// pour laquelle « JS passe avant CSS » (§13 du maître). La différer, c'est
// concevoir la surface publique du DOM contre les seuls besoins du
// constructeur d'arbre, qui n'a besoin d'AUCUN des trois verbes.
// RETIRER CE PARAGRAPHE le jour où `web/bind` construit un `DomHost`.
//
// ⚠️ ET UN ANGLE MORT SUPPOSÉ QUI N'EN EST PAS UN ICI, MESURÉ PAR LA TÂCHE 12.
// La doctrine du dépôt dit que `tools/atteignabilite.py` ne peut PAS voir une
// virtuelle : la vtable la référence même si personne ne l'appelle, et le §15.3
// comme la docstring de l'outil en font l'exemple canonique. C'EST FAUX SUR CET
// ARBRE, et pour une raison qui est exactement le défaut ci-dessus : la vtable
// de `DomHost` n'est référencée que par son constructeur, qui est lui-même
// mort, donc `--gc-sections` jette la vtable ET les cinq virtuelles avec elle.
// L'outil les nomme toutes les cinq, plus le constructeur, plus
// `collect_text()`. Le filet O5 reste le bon filet -- mais « hors de portée de
// l'outil » ne se cite pas ici : ça se mesure, et la mesure dit l'inverse. Le
// jour où `web/bind` construira un `DomHost`, l'angle mort redeviendra réel.
class DomHost final : public HostObject {
 public:
  explicit DomHost(Document& doc);

  [[nodiscard]] HostStatus get_property(NodeId, std::string_view, HostValue&) const override;
  [[nodiscard]] HostStatus set_property(NodeId, std::string_view, const HostValue&) override;
  [[nodiscard]] HostStatus call_method(NodeId, std::string_view,
                                       const std::vector<HostValue>&, HostValue&) override;
  [[nodiscard]] std::vector<std::string> property_names(NodeId) const override;
  [[nodiscard]] std::vector<std::string> method_names(NodeId) const override;

  // LE CROCHET DE document.write(), ET C'EST UN std::function PLUTÔT QU'UN
  // POINTEUR SUR `HtmlParser` PRÉCISÉMENT POUR ÉVITER L'ARÊTE `web/dom ->
  // web/html` : `DomHost` ne connaît de l'analyseur que la SIGNATURE de
  // `document_write()`, jamais son type. Non posé (`write_` vide) par
  // défaut, ce qui donne à `call_method(root, "write", …)` sans crochet une
  // issue NOMMÉE (`Throws`) plutôt qu'un silence.
  //
  // ⚠️ ORPHELINE DÉCLARÉE DE PRODUCTION : son appelant de production est
  // `HtmlPage`, au J3, qui posera `host.set_write_hook([this](std::string_view
  // s) { return parser_.document_write(s); })` à la construction de la page.
  // Le J2 n'a que `tests/test_web_reentrance.cpp` pour appelant -- exactement
  // le défaut n° 10 du §9 bis de docs/REPRISE.md, assumé. CE COMMENTAIRE DOIT
  // ÊTRE RETIRÉ le jour où HtmlPage pose ce crochet.
  using WriteHook = std::function<WriteOutcome(std::string_view)>;
  void set_write_hook(WriteHook h);

 private:
  // POINTEUR, PAS RÉFÉRENCE : `DomHost` doit rester affectable en pratique
  // (un test le reconstruit), et une référence membre l'interdirait. Le
  // `Document` référencé au constructeur DOIT survivre à `DomHost` -- même
  // contrat de durée de vie que `Mutation`.
  Document* doc_;
  WriteHook write_;
};

}  // namespace sshos::web::dom
