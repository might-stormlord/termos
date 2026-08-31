#include "web/html/input_stream.hpp"

#include <string>

#include "harness.hpp"

using namespace sshos::web::html;

TEST(web_html_input_stream_reads_bytes_and_tracks_the_document_offset) {
  InputStream s;
  s.append("ab");
  CHECK_EQ(s.pos(), size_t(0));
  CHECK_EQ(s.peek(), 'a');
  CHECK_EQ(s.peek(1), 'b');
  CHECK_EQ(s.pos(), size_t(0));   // peek NE CONSOMME PAS
  CHECK_EQ(s.next(), 'a');
  CHECK_EQ(s.pos(), size_t(1));
  s.append("c");                  // ajouter PENDANT la lecture est le cas normal
  CHECK_EQ(s.next(), 'b');
  CHECK_EQ(s.next(), 'c');
  CHECK_EQ(s.pos(), size_t(3));

  // ⚠️ -1 NE VEUT PAS DIRE « fin du document » : il faut lire closed() pour
  // trancher. Un tokeniseur qui ne le fait pas ÉCHOUE TOUTE COMPARAISON
  // MULTI-OCTETS À UNE FRONTIÈRE DE TRANCHE -- LE défaut classique d'un
  // tokeniseur reprenable.
  CHECK_EQ(s.next(), -1);
  CHECK_EQ(s.peek(), -1);
  CHECK(!s.closed());
  s.close();
  CHECK(s.closed());
  CHECK_EQ(s.peek(), -1);
  s.close();                      // idempotent : HtmlPage y passe une seule
  CHECK(s.closed());              // fois, mais rien ne doit dépendre de ça
}

TEST(web_html_input_stream_unconsume_walks_back_and_never_past_zero) {
  InputStream s;
  s.append("<div>");
  CHECK_EQ(s.next(), '<');
  CHECK_EQ(s.next(), 'd');
  s.unconsume(2);                 // « reconsume in state X »
  CHECK_EQ(s.pos(), size_t(0));
  CHECK_EQ(s.next(), '<');
  s.unconsume();                  // par défaut : un seul octet
  CHECK_EQ(s.pos(), size_t(0));
  s.unconsume(999);               // NE PASSE JAMAIS SOUS ZÉRO : un pos_ qui
  CHECK_EQ(s.pos(), size_t(0));   // déborde par le bas indexerait n'importe où
  CHECK_EQ(s.peek(4), '>');
  CHECK_EQ(s.peek(5), -1);
  CHECK_EQ(s.peek(100000), -1);   // ni lecture hors bornes, ni débordement
}
