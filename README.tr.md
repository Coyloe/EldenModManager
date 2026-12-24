<div align="center">

<img src="docs/banner.png" alt="Elden Mod Manager" width="100%">

[English](README.md) &nbsp;·&nbsp; **Türkçe** &nbsp;·&nbsp; [简体中文](README.zh-CN.md)

**Modlarınızı kurup düzenleyin, kayıtlarınızı koruyun ve oynayın: hepsi tek pencerede.**

### [⬇&nbsp; Windows için indir](https://github.com/Coyloe/EldenModManager/releases/latest)

</div>

> [!WARNING]
> **Modlar yalnızca çevrimdışı oyun içindir.** Modlu oyunla, verilen eşyayla ya da düzenlenmiş kayıtla resmi
> sunuculara bağlanmayın; ban yiyebilirsiniz. Başlamadan önce kayıtlarınızı yedekleyin.

## Neler yapabilirsiniz?

- **Modlar:** pencereye sürükleyip kurun, tek tıkla açıp kapatın, sıralayın, klasör ve profil yapın, aynı oyun verisini (`regulation.bin`), yazıları, hareketleri, menüleri ya da efektleri değiştiren modları birleştirin, hepsini yedekleyin.
- **İnceleme:** modun değiştirdiği teçhizatı 3D görün, çakışan dosyaları bulun.
- **Çökmeler:** modların yarısını kapata kapata sorunlu modu bulun.
- **Kayıtlar:** elle ya da oyun açılışında otomatik yedekleyin, geri yükleyin, rün ve nitelikleri düzenleyin.
- **Eşya ve co-op:** oyundaki karakterinize eşya verin; Seamless Co-op şifresi ve ayarları (mod pakete dahil değildir).
- **Co-op listesi:** co-op için ayrı mod listesi ve arkadaşlarla karşılaştırma için davet kodu; geri yükleme noktaları ve oturum geçmişi.
- **Yeni (1.4.0):** Basitleştirilmiş Çince; Nexus'taki "Mod Manager Download" düğmesi ve mod güncellemeleri (kendi API anahtarınızla); modun neyi değiştirdiğini gösteren liste; önceki sürüme dönme; başka bir kayıttan karakter ekleme; Randomizer desteği; sorun raporu.
- **Oyun:** yükleyiciyi tek tıkla kurun, Easy Anti-Cheat'i kapatıp açın, oyunu başlatın.

## Kurulum

1. [Son sürümden](https://github.com/Coyloe/EldenModManager/releases/latest) `EldenModManager-Setup.exe` dosyasını indirip çalıştırın.
2. ELDEN RING `Game` klasörü kendiliğinden bulunmazsa seçin.
3. Yükleyiciyi kurun, mod ekleyin, Easy Anti-Cheat'i kapatıp oyunu başlatın.

Windows ve oyunun Steam sürümü gerekir. Program kod imzalı olmadığı için Windows ilk açılışta uyarabilir.

## İndirdiğin dosyayı kontrol et

GitHub'ın kendi bilgisayarlarında derlenen sürümler, kurulum dosyasının bu kaynak koddan çıktığını gösteren herkese
açık bir kanıt taşır. [GitHub CLI](https://cli.github.com/) kuruluysa:

```
gh attestation verify EldenModManager-Setup.exe --repo Coyloe/EldenModManager
```

İndirmenin yanındaki `SHA256SUMS.txt` dosyası da parmak izini verir. Program, kendi loader'ını ya da EAC anahtar
dosyasını, yanındaki dosya kendisiyle gelen dosya değilse oyun klasörüne kopyalamaz. Yalnızca bu sayfadan ya da Nexus
sayfasından indir; modlar da bilgisayarında çalışan programlardır, sadece güvendiğin yerden kur.

---

<div align="center">
<sub>Resmi olmayan hayran projesidir. FromSoftware ya da Bandai Namco ile bir bağı yoktur.</sub>
</div>
