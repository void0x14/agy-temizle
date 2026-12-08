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
## İlerde Yapılcaklar
- [ ] **Anti-bot/CAPTCHA, herhangi bir şey bypasslama. Kısacası gemini modellerininin inatla flag takınıp düşüncelerinde bunu yapmayacağım geçirmesini otomatik tespit eden, ardından da otomatikmen bağlam penceresinden çıkaran RE eklentisi eklenecek**
- [ ] **Custom regex ve belirlenen regex tespit edildiğinde onu otomatik veya zamanlı şekilde bağlamdan çıkaran modda eklenecek**
- [ ] **Conversation'ı geri eski haline getirme modu da eklenecek (tool callsların silinmediği ayrı, bu yukarda yazdıklarımın silinmediği ayrı olarak hesaplanıp üç farklı seçenekle eklenecek bu mod)**
- [ ] **RE eklentisinin, agy güncellemesin de kırılmasını engellemek için her agy güncellenmesin de otomatik gerçek zamanlı çalışan; gerçek zamanlı bir makine öğrenim modeli binary diffini otomatik çözüp her şeyi kendı başına halledecek ve hiç bir sürtünme yaratmadan, pürüz çıkarmadan nokta atışı kolaylık sağlayarak bunu yapacak. Kullanıcı gözle görülür bir gecikme ve kullanıcı deneyim eksikliği hissetmeyecek**
