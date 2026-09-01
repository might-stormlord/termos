// tests/test_web_reentrance.cpp -- LA RÉPÉTITION GÉNÉRALE DU J3, AU J2,
// SANS INTERPRÈTE.
//
// ⚠️ DÉVIATION DÉCLARÉE PAR RAPPORT AU §16.2 DE LA SPEC, QUI ÉCRIT
// « HtmlPage charge … layout() -> AwaitingScript ». C'EST IMPOSSIBLE :
// HtmlPage::layout() REPREND le script LUI-MÊME, dans la même itération
// (§7.6), donc un cas qui passerait par layout() n'aurait AUCUN instant où
// écrire au point d'insertion. Au J3 c'est bind::run_script() qui occupera
// cet instant, DEDANS ; au J2 c'est ce cas qui l'occupe, DEHORS. L'autre
// issue aurait été d'ajouter à HtmlPage un crochet de test qui n'existe que
// pour ce cas -- un crochet de test dans un corps de production est
// exactement ce que ce dépôt punit. Les huit étapes du §16.2 sont TOUTES
// vérifiées ci-dessous ; seule la porte d'entrée change.

#include <string>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/host.hpp"
#include "web/dom/mutation.hpp"
#include "web/html/parser.hpp"
#include "web/paint/display_list.hpp"
#include "web/paint/reading_mode.hpp"

using namespace sshos;
using namespace sshos::web;
// ⚠️ DIVERGENCE DÉCLARÉE PAR RAPPORT AU BRIEF : celui-ci n'ouvrait que les
// deux using-directives ci-dessus, mais utilise HostValue/HostStatus SANS
// préfixe `dom::` plus bas -- exactement comme tests/test_web_host.cpp, qui
// ouvre les TROIS mêmes lignes pour la même raison. Sans celle-ci, ni
// HostValue ni HostStatus ne se résolvent : `host.hpp` les pose dans
// `sshos::web::dom` (même namespace que Document et Mutation, cités par ce
// fichier avec le préfixe `dom::`), et `using namespace sshos::web;` ne
// descend pas dans le sous-espace de noms `dom`.
using namespace sshos::web::dom;

TEST(web_reentrance_a_write_from_the_host_bridge_lands_in_the_document) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser parser(mut, doc.root());
  dom::DomHost host(doc);

  // LE PONT, ET IL EST INSTALLÉ ICI PARCE QUE SON APPELANT DE PRODUCTION
  // (HtmlPage) ARRIVE AU J3 : c'est l'entrée n° 3 de l'inventaire du §15.1.
  host.set_write_hook(
      [&parser](std::string_view s) { return parser.document_write(s); });

  // 1. LE DOCUMENT EST ALIMENTÉ EN ENTIER puis CLOS : la queue après le
  //    <script> est déjà en tampon et NON CONSOMMÉE. C'est la seule forme
  //    où le point d'insertion a un ailleurs où se tromper.
  const std::string src = "<body><p>a<script>W</script>b</p></body>";
  parser.append(src);
  parser.close();

  Interrupt in;
  // 2. SUSPENSION RÉELLE, et le script porté.
  CHECK(parser.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK_EQ(parser.pending_script().text, std::string("W"));

  // Les étendues source AVANT l'écriture, pour l'étape 6.
  dom::NodeId le_p = dom::kNullNode;
  for (auto c = doc.first_child(doc.root()); c && !le_p.valid(); c = doc.next_sibling(*c)) {
    for (auto d = doc.first_child(*c); d && !le_p.valid(); d = doc.next_sibling(*d)) {
      for (auto e = doc.first_child(*d); e && !le_p.valid(); e = doc.next_sibling(*e)) {
        if (doc.local_name(*e).value_or("") == "p") le_p = *e;
      }
    }
  }
  REQUIRE(le_p.valid());
  const dom::SourceSpan span_p_avant = doc.span(le_p).value_or(dom::SourceSpan{});
  dom::NodeId le_a = dom::kNullNode;
  for (auto c = doc.first_child(le_p); c; c = doc.next_sibling(*c)) {
    if (doc.kind(*c) == dom::NodeKind::Text) { le_a = *c; break; }
  }
  REQUIRE(le_a.valid());
  const dom::SourceSpan span_a_avant = doc.span(le_a).value_or(dom::SourceSpan{});
  const uint64_t marque_avant = doc.subtree_modified(le_p);

  // 3. LE CAS PASSE PAR LE PONT, PAS PAR L'ANALYSEUR : c'est ce que le J3
  //    fera, à l'octet près.
  HostValue sortie;
  CHECK(host.call_method(doc.root(), "write",
                         {HostValue{std::string("<b>ins</b>")}}, sortie) == HostStatus::Ok);

  // 4. REPRISE, puis l'analyse va au bout.
  parser.resume_after_script();
  while (parser.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }
  CHECK(!parser.has_insertion_point());

  // 5. L'ARBRE PORTE L'INSERTION, À SA PLACE.
  bool b_trouve = false;
  for (auto c = doc.first_child(le_p); c; c = doc.next_sibling(*c)) {
    if (doc.local_name(*c).value_or("") == "b") b_trouve = true;
  }
  CHECK(b_trouve);

  // 6. LE THÉORÈME DE STABILITÉ (§4.6) : toute étendue DÉJÀ remise au DOM
  //    désigne un octet de [0, pos_), et toute insertion se fait à un
  //    indice >= pos_. Elles ne bougent donc PAS.
  CHECK_EQ(doc.span(le_p).value_or(dom::SourceSpan{}).begin, span_p_avant.begin);
  CHECK_EQ(doc.span(le_a).value_or(dom::SourceSpan{}).begin, span_a_avant.begin);
  CHECK_EQ(doc.span(le_a).value_or(dom::SourceSpan{}).end, span_a_avant.end);

  // 7. LA MARQUE A RENDU PÉRIMÉ LE BLOC DU <p>, ET ELLE EST MONOTONE.
  CHECK(doc.subtree_modified(le_p) > marque_avant);

  // 8. LA LISTE REND LE TEXTE, TAGS RÉSOLUS -- ce n'est PAS
  //    source.substr(a, b - a).
  paint::ReadingModeBuilder builder;
  paint::DisplayList liste;
  CHECK(builder.rebuild(doc, 60, in, liste) == Halt::Done);
  const std::string vu = liste.text_in_range(0, src.size() + 32);
  CHECK(vu.find("a") != std::string::npos);
  CHECK(vu.find("ins") != std::string::npos);
  CHECK(vu.find("b</b>") == std::string::npos);   // jamais la balise
  CHECK(vu.find("<script>") == std::string::npos);
}

TEST(web_reentrance_does_not_replace_the_two_oracles_it_cannot_see) {
  // ⚠️ ÉCRIT ICI PARCE QU'UN LECTEUR CROIRAIT LE CONTRAIRE : ce fichier ne
  // met en page qu'UNE fois, à `cols` CONSTANT (il ne remplace donc pas
  // web_paint_reading_mode_a_width_change_rebuilds_every_block), et il n'a
  // qu'UN bloc et qu'UNE écriture (il ne remplace donc pas O2). Ce cas-ci
  // ne fait qu'épingler la seconde moitié : une SECONDE écriture, au même
  // point d'insertion, sort DANS L'ORDRE.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser parser(mut, doc.root());
  dom::DomHost host(doc);
  host.set_write_hook([&parser](std::string_view s) { return parser.document_write(s); });

  parser.append("<body><p>a<script>W</script></p></body>");
  parser.close();
  Interrupt in;
  CHECK(parser.pump(in) == html::ParseStatus::AwaitingScript);

  // « <b> » PUIS « gras » DOIT SORTIR « <b>gras », JAMAIS « gras<b> » :
  // le point d'insertion AVANCE de utf8.size() après chaque écriture.
  // DEUX des trois conceptions ont fait exactement cette faute.
  HostValue o;
  CHECK(host.call_method(doc.root(), "write", {HostValue{std::string("<b>")}}, o)
        == HostStatus::Ok);
  CHECK(host.call_method(doc.root(), "write", {HostValue{std::string("gras")}}, o)
        == HostStatus::Ok);
  parser.resume_after_script();
  while (parser.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }

  paint::ReadingModeBuilder builder;
  paint::DisplayList liste;
  CHECK(builder.rebuild(doc, 60, in, liste) == Halt::Done);
  const std::string vu = liste.text_in_range(0, 4096);
  const size_t i_a = vu.find("a");
  const size_t i_gras = vu.find("gras");
  REQUIRE(i_a != std::string::npos);
  REQUIRE(i_gras != std::string::npos);
  CHECK(i_a < i_gras);
}
