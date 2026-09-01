// LES TROIS ORACLES DU §16.1, ÉCRITS AVANT LE RESTE DU TOKENISEUR.
//
// Contre le tokeniseur RÉDUIT de la tâche 2 ils ne trouvent rien : c'est normal,
// et c'est la preuve qu'ils tournent. Ils deviennent le filet dans lequel la
// tâche 5 fera atterrir soixante-treize états neufs.
#include <cstdio>
#include <string>
#include <vector>

#include "harness.hpp"
#include "html_oracles.hpp"
#include "web/dom/write_outcome.hpp"
#include "web/html/input_stream.hpp"

TEST(web_html_oracle_o1_the_token_stream_ignores_the_feed_schedule) {
  // CE QU'IL TUE : tout état laissé dans une variable LOCALE à travers un
  // `return` -- le défaut qu'un tokeniseur suspendable INVENTE -- et toute
  // comparaison multi-octets qui ne lit pas closed().
  //
  // TROIS AXES DE DÉCOUPAGE : un seul bloc (la référence), UN OCTET PAR
  // TRANCHE (le pire cas), et N TRANCHES ALÉATOIRES tirées d'une graine
  // nommée -- un échec se rejoue depuis cette graine seule.
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    CHECK(!ref.stuck);
    oracles::FeedPlan un_octet;
    un_octet.slices = {1};
    oracles::FeedPlan irregulier;
    irregulier.slices = {3, 1, 7, 2, 11, 1, 5};
    const oracles::Run a = oracles::drive(doc, un_octet);
    const oracles::Run b = oracles::drive(doc, irregulier);
    CHECK(!a.stuck);
    CHECK(!b.stuck);
    CHECK_EQ(oracles::same_stream(ref, a), std::string());
    CHECK_EQ(oracles::same_stream(ref, b), std::string());

    for (uint64_t graine : {uint64_t{1}, uint64_t{0x9E3779B97F4A7C15ULL},
                            uint64_t{20260827}, uint64_t{0xDEADBEEFCAFEBABEULL}}) {
      oracles::Rng rng{graine};
      oracles::FeedPlan alea;
      alea.slices = oracles::tranches_aleatoires(rng, 32);
      const oracles::Run c = oracles::drive(doc, alea);
      CHECK(!c.stuck);
      CHECK_EQ(oracles::same_stream(ref, c),
               std::string());  // graine dans alea.slices, rejouable
    }
  }
}

TEST(web_html_oracle_o1_the_token_stream_ignores_interruptions) {
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    oracles::FeedPlan hache;
    hache.slices = {5, 1, 3};
    hache.interrupt_always = true;
    const oracles::Run a = oracles::drive(doc, hache);
    CHECK(!a.stuck);
    CHECK_EQ(oracles::same_stream(ref, a), std::string());
  }
  // ⚠️ ET LA REPRISE DOIT AVOIR EU LIEU. Un `Interrupt` qui ne coupe jamais
  // rendrait ce cas vert sans rien exercer : c'est exactement le test
  // complaisant que le §16.3 interdit.
  oracles::FeedPlan hache;
  hache.interrupt_always = true;
  const oracles::Run gros = oracles::drive(std::string(20000, 'x'), hache);
  CHECK(gros.interruptions > 0);
  CHECK_EQ(oracles::same_stream(oracles::drive(std::string(20000, 'x'), {}), gros),
           std::string());
}

TEST(web_html_oracle_o1_the_token_stream_ignores_compaction) {
  // kCompactAt abaissé à 64 octets : un document de quelques kilo-octets
  // compacte des dizaines de fois pendant sa tokenisation.
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    oracles::FeedPlan serre;
    serre.slices = {17};
    serre.compact_at = 64;
    const oracles::Run a = oracles::drive(doc, serre);
    CHECK(!a.stuck);
    CHECK_EQ(oracles::same_stream(ref, a), std::string());

    // ⚠️ ET UN SEUIL SOUS LA MARGE DE RECONSOMMATION (16 < kUnconsumeMargin,
    // qui vaut 64) : c'est alors la MARGE qui doit dominer, pas le seuil.
    // Sans le second terme du garde de compact(), `drop = pos_ -
    // kUnconsumeMargin` deborde par en dessous et le tampon part en morceaux.
    oracles::FeedPlan minuscule;
    minuscule.slices = {5};
    minuscule.compact_at = 16;
    const oracles::Run m = oracles::drive(doc, minuscule);
    CHECK(!m.stuck);
    CHECK_EQ(oracles::same_stream(ref, m), std::string());
  }
  oracles::FeedPlan serre;
  serre.slices = {17};
  serre.compact_at = 64;
  const oracles::Run gros = oracles::drive("<p>" + std::string(8000, 'a') + "</p>", serre);
  CHECK(gros.compactions > 0);   // sinon le cas ci-dessus ne prouve rien
}

TEST(web_html_oracle_o2_an_insertion_equals_the_concatenated_document) {
  // POUR TOUT DOCUMENT D ET TOUTE CHAÎNE **NON VIDE** B : alimenter D EN
  // ENTIER, tokeniser jusqu'à `s`, écrire B au point d'insertion, reprendre.
  // Le flux doit être identique à celui d'une tokenisation d'un seul bloc de
  // D[0,s) + B + D[s,·).
  const std::string d = "<p>avant</p><p>apres</p>";
  const std::string b = "<b>ins</b>";
  size_t mid_total = 0;
  for (size_t s = 0; s <= d.size(); ++s) {
    oracles::FeedPlan plan;
    plan.write = b;
    plan.write_at = s;
    const oracles::Run avec = oracles::drive(d, plan);
    CHECK(!avec.stuck);
    mid_total += avec.midbuffer_insertions;
    const std::string concat = d.substr(0, avec.inserted_at) + b + d.substr(avec.inserted_at);
    const oracles::Run ref = oracles::drive(concat, {});
    // ⚠️ LES DÉCALAGES SONT COMPARÉS AUSSI, ET C'EST PLUS FORT QUE LE §16.1.
    // La spec autorise une DIFFÉRENCE de décalages (« les octets insérés
    // héritent du décalage du point d'insertion ») : cette clause a été écrite
    // pour un tampon en CORDE. Avec un tampon PLAT et pos() = base_ + indice,
    // insérer à `at` renumérote la queue exactement comme la concaténation le
    // ferait, et les deux flux coïncident au décalage près de RIEN. Si cette
    // assertion tombe, c'est un DÉFAUT d'insert_at(), pas une licence pour
    // relâcher l'oracle.
    CHECK_EQ(oracles::same_stream(ref, avec), std::string());
  }
  // ⚠️ LA PARADE MÉCANIQUE DU §16.1, ET ELLE N'EST PAS DÉCORATIVE. Une
  // insertion qui tombe toujours à buf_.size() est un `append` NU : jamais un
  // memmove, jamais un rebasage, et l'oracle passe au vert en ne prouvant
  // rien. UN LOT OÙ CE COMPTEUR RESTE À ZÉRO ÉCHOUE.
  std::fprintf(stderr, "  [O2] insertions a `at < buf_.size()` : %zu sur %zu positions\n",
               mid_total, d.size() + 1);
  CHECK(mid_total > 0);
}

TEST(web_html_oracle_o2_two_writes_come_out_in_order) {
  // LA LOI D'ORDRE. DEUX DES TROIS CONCEPTIONS INDÉPENDANTES ont inséré
  // bêtement à pos_ sans avancer le point d'insertion : elles sortaient
  // « gras<b> ».
  sshos::web::html::InputStream in;
  in.append("Z");
  in.push_insertion_point();
  CHECK(in.write_at_insertion_point("<b>") == sshos::web::dom::WriteOutcome::Written);
  CHECK(in.write_at_insertion_point("gras") == sshos::web::dom::WriteOutcome::Written);
  in.pop_insertion_point();
  in.close();
  std::string lu;
  for (int c = in.next(); c >= 0; c = in.next()) lu += static_cast<char>(c);
  CHECK_EQ(lu, std::string("<b>grasZ"));
}

TEST(web_html_oracle_o2_concatenation_equals_two_writes) {
  // LA LOI DE CONCATÉNATION : write("A"); write("B") == write("AB").
  // ⚠️ LES DEUX PLANS DIFFÈRENT VRAIMENT (write_in_two_halves). Une rédaction
  // comparait ici deux FeedPlan identiques : une égalité vraie par
  // construction, c'est-à-dire un cas qui n'asserte rien.
  const std::string d = "<p>avant</p><p>apres</p>";
  oracles::FeedPlan un_seul;
  un_seul.write = "AB";
  un_seul.write_at = 8;
  oracles::FeedPlan deux;
  deux.write = "AB";
  deux.write_at = 8;
  deux.write_in_two_halves = true;
  const oracles::Run a = oracles::drive(d, un_seul);
  const oracles::Run b = oracles::drive(d, deux);
  CHECK(!a.stuck);
  CHECK(!b.stuck);
  CHECK_EQ(a.inserted_at, b.inserted_at);
  CHECK_EQ(oracles::same_stream(a, b), std::string());
  // Et la version « deux écritures », menée à la main sur le flux nu.
  sshos::web::html::InputStream s1, s2;
  s1.append("Q"); s1.push_insertion_point();
  (void)s1.write_at_insertion_point("A");
  (void)s1.write_at_insertion_point("B");
  s2.append("Q"); s2.push_insertion_point();
  (void)s2.write_at_insertion_point("AB");
  s1.close(); s2.close();
  std::string l1, l2;
  for (int c = s1.next(); c >= 0; c = s1.next()) l1 += static_cast<char>(c);
  for (int c = s2.next(); c >= 0; c = s2.next()) l2 += static_cast<char>(c);
  CHECK_EQ(l1, l2);
  CHECK_EQ(l1, std::string("ABQ"));
}

TEST(web_html_oracle_o2_an_insertion_survives_a_compaction) {
  // LE CHEMIN QUI EXERCE LE REBASAGE D'insertion_points_ : une compaction
  // PENDANT qu'une insertion est vivante. kCompactAt est abaissé exprès ; à sa
  // valeur de production (64 Kio) aucune fixture ne l'atteindrait.
  const std::string d = "<p>" + std::string(2000, 'a') + "</p><p>fin</p>";
  oracles::FeedPlan plan;
  plan.compact_at = 128;
  plan.write = "<b>ins</b>";
  plan.write_at = 1500;
  const oracles::Run avec = oracles::drive(d, plan);
  CHECK(!avec.stuck);
  CHECK(avec.compactions > 0);            // sinon le cas ne prouve rien
  CHECK(avec.midbuffer_insertions > 0);   // sinon c'est un append nu
  const std::string concat =
      d.substr(0, avec.inserted_at) + plan.write + d.substr(avec.inserted_at);
  CHECK_EQ(oracles::same_stream(oracles::drive(concat, {}), avec), std::string());
}

TEST(web_html_oracle_o3_the_spans_partition_the_document) {
  // UNE SEULE ASSERTION, ET C'EST ELLE QUI REND LES DÉCALAGES DIGNES DE
  // CONFIANCE POUR text_in_range(). Ce qu'elle tue : la compaction qui oublie
  // de rebaser.
  oracles::FeedPlan bloc;
  oracles::FeedPlan un_octet;
  un_octet.slices = {1};
  oracles::FeedPlan serre;
  serre.slices = {13};
  serre.interrupt_always = true;
  serre.compact_at = 64;
  for (const std::string& doc : oracles::corpus()) {
    if (doc.empty()) continue;   // un document vide n'a qu'un EofToken en [0,0)
    for (const oracles::FeedPlan& plan : {bloc, un_octet, serre}) {
      const oracles::Run r = oracles::drive(doc, plan);
      CHECK(!r.stuck);
      CHECK_EQ(oracles::check_partition(r), std::string());
    }
  }
}

TEST(web_html_oracle_o3_the_spans_partition_the_document_under_insertion) {
  // LA DÉGRADATION ANNONCÉE PAR LE §16.1 (« non décroissante ») N'A PAS LIEU :
  // le tampon est PLAT, l'insertion renumérote la queue, et la partition reste
  // EXACTE, sur [0, |D| + |B|). Exercé, et non supposé.
  //
  // ⚠️ ET LE DOCUMENT EST LONG EXPRÈS. Une rédaction posait `compact_at = 96`
  // sur un document de 31 octets : la compaction exige `pos_ > kUnconsumeMargin`
  // (64), donc elle n'y survenait JAMAIS, et le paramètre était décoratif --
  // l'oracle annonçait « sous compaction » et ne compactait rien. Mesuré : 0
  // compaction sur les 31 plans. Les compteurs ci-dessous ferment ce trou de la
  // même façon que `mid_total` ferme celui d'O2 : par une statistique, pas par
  // une intention.
  std::string d;
  for (int i = 0; i < 20; ++i) d += "<p>bloc" + std::to_string(i) + "</p>";
  size_t compactions = 0, mid_total = 0;
  for (size_t s = 1; s < d.size(); ++s) {
    oracles::FeedPlan plan;
    plan.write = "<i>x</i>";
    plan.write_at = s;
    plan.compact_at = 80;
    const oracles::Run r = oracles::drive(d, plan);
    CHECK(!r.stuck);
    CHECK_EQ(oracles::check_partition(r), std::string());
    compactions += r.compactions;
    mid_total += r.midbuffer_insertions;
  }
  std::fprintf(stderr,
               "  [O3] sous insertion : %zu compactions, %zu insertions a "
               "`at < buf_.size()` sur %zu plans\n",
               compactions, mid_total, d.size() - 1);
  CHECK(compactions > 0);   // sinon « sous compaction » est un mot, pas un fait
  CHECK(mid_total > 0);     // sinon c'est un append nu
}
