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
  {"mi", {"Ngā Mata", "Aunoa", "Tētahi ki Runga Ake i Tētahi", "Taha ki te Taha", "Kia Nui Tētahi", "Matapihi e Rua", "Whakawhitia ngā Mata", "Katia te Taupoki", "Huakina te Taupoki"}},
  {"zh-CN", {"屏幕布局", "自动", "上下排列", "左右排列", "一大一小", "两个窗口", "交换屏幕", "合上机盖", "打开机盖"}},
  {"zh-TW", {"螢幕", "自動", "上下排列", "左右並排", "其中一個放大", "兩個視窗", "交換螢幕", "闔上機蓋", "打開機蓋"}},
  {"hi", {"स्क्रीन", "ऑटोमैटिक", "एक के ऊपर एक", "साथ-साथ", "एक बड़ी", "दो विंडो", "स्क्रीन आपस में बदलें", "ढक्कन बंद करें", "ढक्कन खोलें"}},
  {"id", {"Layar", "Otomatis", "Atas dan bawah", "Berdampingan", "Satu besar", "Dua jendela", "Tukar layar", "Lipat konsol", "Buka lipatan konsol"}},
  {"vi", {"Màn hình", "Tự động", "Trên và dưới", "Cạnh nhau", "Một lớn, một nhỏ", "Hai cửa sổ", "Đổi chỗ hai màn hình", "Gập nắp máy", "Mở nắp máy"}},
  {"th", {"หน้าจอ", "อัตโนมัติ", "บนและล่าง", "เคียงข้างกัน", "ใหญ่หนึ่งจอ", "สองหน้าต่าง", "สลับหน้าจอ", "ปิดฝาเครื่อง", "เปิดฝาเครื่อง"}},
  {"ar", {"الشاشات", "تلقائي", "إحداهما فوق الأخرى", "جنباً إلى جنب", "واحدة كبيرة", "نافذتان", "تبديل الشاشتين", "إغلاق الغطاء", "فتح الغطاء"}},
  {"fr", {"Écrans", "Automatique", "L'un au-dessus de l'autre", "Côte à côte", "Un en grand", "Deux fenêtres", "Échanger les écrans", "Fermer le clapet", "Ouvrir le clapet"}},
  {"ru", {"Экраны", "Автоматически", "Один над другим", "Рядом", "Один большой", "Два окна", "Поменять экраны местами", "Закрыть крышку", "Открыть крышку"}},
  {"es", {"Pantallas", "Automático", "Una encima de la otra", "Una al lado de la otra", "Una grande", "Dos ventanas", "Intercambiar las pantallas", "Cerrar la tapa", "Abrir la tapa"}},
  {"pt-BR", {"Telas", "Automático", "Uma acima da outra", "Lado a lado", "Uma grande", "Duas janelas", "Trocar as telas", "Fechar a tampa", "Abrir a tampa"}},
  {"de", {"Bildschirme", "Automatisch", "Übereinander", "Nebeneinander", "Einer groß", "Zwei Fenster", "Bildschirme tauschen", "Konsole zuklappen", "Konsole aufklappen"}},
  {"ja", {"画面の配置", "自動", "上下に並べる", "左右に並べる", "片方を大きく", "2 つのウィンドウ", "画面を入れ替える", "本体を折りたたむ", "本体を開く"}},
  {"ko", {"화면 배치", "자동", "위아래로", "좌우로", "하나를 크게", "창 두 개", "화면 맞바꾸기", "본체 접기", "본체 펼치기"}},
  {"it", {"Schermi", "Automatica", "Uno sopra l'altro", "Affiancati", "Uno grande", "Due finestre", "Scambia gli schermi", "Chiudi il coperchio", "Apri il coperchio"}},
  {"pl", {"Ekrany", "Automatycznie", "Jeden nad drugim", "Obok siebie", "Jeden duży", "Dwa okna", "Zamień ekrany", "Zamknij klapkę", "Otwórz klapkę"}},
  {"uk", {"Екрани", "Автоматично", "Один над одним", "Поруч", "Один великий", "Два вікна", "Поміняти екрани місцями", "Закрити кришку", "Відкрити кришку"}},
  {"tr", {"Ekranlar", "Otomatik", "Üst üste", "Yan yana", "Biri büyük", "İki pencere", "Ekranların yerini değiştir", "Kapağı kapat", "Kapağı aç"}},
  {"en-x-pirate", {"Screens", "Automatic", "One Above the Other", "Side by Side", "One Large", "Two Windows", "Swap the Screens", "Batten Down the Lid", "Heave Open the Lid"}},
};

const Words* s_words = ALL;

// As the menu does: that language, or the same one of another country
const Words* Find(std::string wanted)
{
  wanted = wanted.substr(0, wanted.find_first_of(".@"));
  for (char& c : wanted)
    if (c == '_') c = '-';
  // Hong Kong and Macau write as Taiwan does, everywhere else as China; "in" is the old code of Indonesian
  if (!strncasecmp(wanted.c_str(), "zh", 2) && (wanted.size() == 2 || wanted[2] == '-'))
  {
    const bool traditional = strcasestr(wanted.c_str(), "-Hant") || strcasestr(wanted.c_str(), "-TW") || strcasestr(wanted.c_str(), "-HK") ||
                             strcasestr(wanted.c_str(), "-MO");
    wanted = traditional && !strcasestr(wanted.c_str(), "-Hans") ? "zh-TW" : "zh-CN";
  }
  if (!strcasecmp(wanted.substr(0, wanted.find('-')).c_str(), "in")) wanted = "id";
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
