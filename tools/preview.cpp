// Host preview: writes the draw calls for each screen to preview/<name>.txt.
// Render them with tools/preview.py. Build from the project root:
//   c++ -std=c++17 -DHOST_TEST -DHOST_PREVIEW tools/preview.cpp \
//       VitaMT4Engine/session.cpp VitaMT4Engine/vault.cpp -lcrypto
#ifndef HOST_TEST
#define HOST_TEST
#endif
#include "../main.cpp"
#include <sys/stat.h>
static void shot(const char *name) {
  std::string path = std::string("preview/") + name + ".txt";
  previewOut = fopen(path.c_str(), "w");
  fprintf(previewOut, "B %u\n", navy);
  screen();
  fclose(previewOut);
  previewOut = nullptr;
}
int main(int argc, char **argv) {
  mkdir("preview", 0755);
  contrast = argc > 1 ? atoi(argv[1]) : 0;
  applyTheme();
  for (int i = 0; i < 345600; i++)
    e.advance();
  netLink = 2;
  snprintf(netStatus, sizeof netStatus, "Wi-Fi connected  192.168.1.89");
  Order o;
  o.size = 20;
  e.place(o);
  o.symbol = 3;
  o.type = 3;
  e.place(o);
  for (int i = 0; i < 400; i++)
    e.advance();
  shot("quotes");
  go(1);
  indicator = 2;
  e.marks[0][1][0] = {3, e.t - 40, e.t - 10, e.market[0].bid - 60,
                      e.market[0].bid + 30};
  shot("chart");
  indicator = 4;
  shot("chart-macd");
  go(2);
  draft = Order{};
  shot("ticket");
  go(3);
  shot("positions");
  go(5);
  shot("accounts");
  input(SCE_CTRL_TRIANGLE);
  creds::enter(cred, creds::Server, "Exness-MT4Trial7");
  creds::enter(cred, creds::Login, "81234567");
  creds::enter(cred, creds::Password, "example");
  cred.field = creds::Save;
  shot("credentials");
  alert = 0;
  go(0);
  shot("quotes-alert");
}
