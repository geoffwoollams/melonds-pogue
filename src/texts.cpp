#include "texts.h"

#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace pogue::texts {

namespace {

struct Words
{
  const char* language;
  const char* text[COUNT];
};

const Words ALL[] = {
  {"en", {"Screens", "Automatic", "One Above the Other", "Side by Side", "One Large", "Two Windows", "Swap the Screens", "Close the Lid", "Open the Lid"}},
  {"mi", {"Ngā Mata", "Aunoa", "Tētahi ki Runga Ake i Tētahi", "Piritaha", "Kia Nui Tētahi", "Matapihi e Rua", "Whakawhitia ngā Mata", "Katia te Taupoki", "Huakina te Taupoki"}},
  {"zh-CN", {"屏幕", "自动", "上下排列", "左右排列", "一大一小", "两个窗口", "交换屏幕", "合上机盖", "打开机盖"}},
  {"fr", {"Écrans", "Automatique", "L'un au-dessus de l'autre", "Côte à côte", "Un grand", "Deux fenêtres", "Échanger les écrans", "Fermer la console", "Ouvrir la console"}},
  {"ru", {"Экраны", "Автоматически", "Один над другим", "Рядом", "Один большой", "Два окна", "Поменять экраны местами", "Закрыть крышку", "Открыть крышку"}},
  {"es", {"Pantallas", "Automático", "Una encima de otra", "Una al lado de otra", "Una grande", "Dos ventanas", "Intercambiar las pantallas", "Cerrar la consola", "Abrir la consola"}},
  {"pt-BR", {"Telas", "Automático", "Uma acima da outra", "Lado a lado", "Uma grande", "Duas janelas", "Trocar as telas", "Fechar o console", "Abrir o console"}},
  {"de", {"Bildschirme", "Automatisch", "Übereinander", "Nebeneinander", "Einer groß", "Zwei Fenster", "Bildschirme tauschen", "Konsole zuklappen", "Konsole aufklappen"}},
  {"ja", {"画面", "自動", "上下に並べる", "左右に並べる", "片方を大きく", "2つのウィンドウ", "画面を入れ替える", "本体を閉じる", "本体を開く"}},
  {"ko", {"화면", "자동", "위아래로", "나란히", "하나를 크게", "창 두 개", "화면 바꾸기", "본체 닫기", "본체 열기"}},
  {"it", {"Schermi", "Automatico", "Uno sopra l'altro", "Affiancati", "Uno grande", "Due finestre", "Scambia gli schermi", "Chiudi la console", "Apri la console"}},
  {"pl", {"Ekrany", "Automatycznie", "Jeden nad drugim", "Obok siebie", "Jeden duży", "Dwa okna", "Zamień ekrany", "Zamknij konsolę", "Otwórz konsolę"}},
  {"uk", {"Екрани", "Автоматично", "Один над одним", "Поруч", "Один великий", "Два вікна", "Поміняти екрани місцями", "Закрити кришку", "Відкрити кришку"}},
  {"tr", {"Ekranlar", "Otomatik", "Üst üste", "Yan yana", "Biri büyük", "İki pencere", "Ekranları değiştir", "Kapağı kapat", "Kapağı aç"}},
  {"en-x-pirate", {"Spyglasses", "As the Wind Blows", "One Aloft, One Below", "Abreast", "One Big 'un", "Two Portholes", "Swap the Spyglasses", "Batten Down the Lid", "Heave Open the Lid"}},
};

const Words* s_words = ALL;

// As the menu does: that language, or the same one of another country
const Words* Find(std::string wanted)
{
  wanted = wanted.substr(0, wanted.find_first_of(".@"));
  for (char& c : wanted)
    if (c == '_') c = '-';
  for (const Words& words : ALL)
    if (!strcasecmp(words.language, wanted.c_str())) return &words;
  const std::string base = wanted.substr(0, wanted.find('-'));
  for (const Words& words : ALL)
    if (const size_t length = std::strcspn(words.language, "-"); std::strcmp(words.language, "en-x-pirate") && length == base.size() &&
        !strncasecmp(words.language, base.c_str(), length))
      return &words;
  return nullptr;
}

const Words* FromDesktop()
{
  const auto get = [](const char* name) { const char* value = std::getenv(name); return std::string(value ? value : ""); };
  std::string list = get("LANGUAGE") + ":";
  for (size_t at; (at = list.find(':')) != list.npos; list.erase(0, at + 1))
    if (const Words* words = at ? Find(list.substr(0, at)) : nullptr) return words;
  for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"})
    if (const std::string value = get(name); !value.empty()) return Find(value);
  return nullptr;
}

} // namespace

void Choose(const std::string& wanted)
{
  s_words = wanted.empty() ? nullptr : Find(wanted);
  if (!s_words) s_words = FromDesktop();
  if (!s_words) s_words = ALL;
}

const char* Say(Text text) { return s_words->text[text]; }
const char* Language() { return s_words->language; }

} // namespace pogue::texts
