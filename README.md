# agy-temizle

Antigravity CLI (`agy`) oturumlarındaki `tool calls` kayıtlarını **veritabanından silmeden** context window'dan çıkaran saf C (GTK4 + SQLite3) arayüzü.

## Ne Yapar?
- **Açık terminal tespiti:** `/proc/*/fd` üzerinden açık `agy` oturumlarını otomatik bulur.
  - Tek oturum açıksa tek tıkla onu temizler.
  - Birden fazla oturum açıksa `/resume` ekranındaki oturum isimleriyle sorar.
- **Manuel hedef:** UUID, oturum adı (Türkçe karakter duyarsız) ya da PrintScreen ile aldığın ekran görüntüsünü doğrudan `Ctrl+V` (veya **Yapıştır**) ile panodan vererek istediğin oturumu temizler (`tesseract` ile okur).
- **Veri kaybı yok:** Promptlar, model thought'ları, model cevapları ve DB'deki tool call satırları durur; yalnızca `status = 5` (`CORTEX_STEP_STATUS_CLEARED`) işaretlenir ve son `gen_metadata` token dökümü senkronlanır.
- **İstatistik:** Hangi oturumda kaç tool call temizlendiğini ve kaç token açıldığını `~/.gemini/antigravity-cli/agy_temizle_stats.tsv` içinde tutar.

## Derleme
```bash
make
./agy-temizle
```

## Hızlı Terminal Kullanımı
```bash
./agy-temizle --aktif
./agy-temizle --temizle "/goal bidaha hala istediklerımı yapmazsan"
./agy-temizle --temizle 8ca3197b-5a1a-40bc-8aea-33c0e0b488ac
./agy-temizle --temizle /yol/ekran_goruntusu.png
```
