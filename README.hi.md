<!-- i18n source: 91e0d5bf48a39d1791d504c099aa34fc0e17dcdb20ee54c7445046cdb4d062d9 -->
# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

> यह [अंग्रेज़ी README](README.md) के खिलाड़ियों वाले हिस्सों का अनुवाद है। अगर कुछ अलग लगे, तो अंग्रेज़ी पाठ ही मान्य है। तकनीकी हिस्से (बिल्ड, मॉड, तकनीकी जानकारी, श्रेय, लाइसेंस) सिर्फ़ [अंग्रेज़ी README](README.md) में हैं।

PKP2NX आपके अपने गेम डंप से **Pokopia** को Switch 1 पर नेटिव रूप से
चलाता है। इसकी शुरुआत traumzip के [Ounce2NX](https://github.com/traumzip/Ounce2NX) से हुई थी,
और यह सिर्फ़ Pokopia (3.0.0 और 2.0.1a) के लिए बना है। यह Switch 1 पर Link Play
(`ldn_mitm`), आपके अपने लोकल नेटवर्क पर चलने वाले Cloud Islands, मॉड, एक
सेव एडिटर और कंसोल पर ही अपडेट जोड़ता है। गेम के इवेंट भी चलते हैं, और गेम के अपने Settings
मेन्यू की टाइम ट्रैवल से आप पुराने इवेंट तक भी जा सकते हैं। आपके पास गेम होना
चाहिए और अपना डंप ख़ुद देना होगा; इसमें गेम का कोई डेटा शामिल नहीं है।

**नई रिलीज़: [PKP1.3.2](../../releases/latest)** ·
**वेबसाइट: [pkp2nx.com](https://pkp2nx.com/)** ·
**[बग रिपोर्ट करें](../../issues)**

अगर PKP2NX आपके लिए चलता है, तो **इस प्रोजेक्ट को स्टार दें** (इस पेज के ऊपर
दाईं ओर ☆ Star बटन)। यह मुफ़्त है, और इससे दूसरे Pokopia खिलाड़ियों को PKP2NX
ढूँढने में मदद मिलती है।


## वेबसाइट

| पेज | उसमें क्या है |
|---|---|
| [इंस्टॉल गाइड](https://pkp2nx.com/install) | क़दम-दर-क़दम निर्देश, और हर रिलीज़ की डाउनलोड सूची |
| [ज़रूरतें](https://pkp2nx.com/requirements) | कंसोल और PC पर क्या चाहिए |
| [फ़ीचर](https://pkp2nx.com/features) | PKP2NX क्या जोड़ता है, सेटिंग्स ऐप की तस्वीरों के साथ |
| [Pokopia गेम गाइड](https://pkp2nx.com/guide) | मुफ़्त खिलाड़ी गाइड: स्किल, हैबिटैट, क्राफ़्टिंग, खाना, इवेंट |
| [मदद और FAQ](https://pkp2nx.com/help) | आम सवालों और समस्याओं के जवाब |
| [परफ़ॉर्मेंस](https://pkp2nx.com/performance) | हर मापा गया रन, चार्ट और इस्तेमाल की गई सेटिंग्स के साथ |
| [टेस्टिंग](https://pkp2nx.com/testing) | अपने कंसोल पर दोहराने वाले टेस्ट, और उन्हें रिपोर्ट करने का तरीक़ा |


<a id="whats-new-in-pkp131"></a>
## समुदाय

NX2NX1 Discord से जुड़ें: [discord.pkp2nx.com](https://discord.pkp2nx.com)। यह NX2 (Switch 2) गेम्स को NX1 (Switch 1) पर पोर्ट करने के अध्ययन और शोध के लिए एक सर्वर है, मुख्य रूप से इसी तरह के Ounce2NX फ़ोर्क्स के लिए। बग रिपोर्ट, टेस्ट के नतीजे और अपने फ़ोर्क की जानकारी साझा करने का स्वागत है। आपके पास गेम की अपनी, कानूनी तरीके से हासिल की हुई कॉपी होनी चाहिए। वहाँ गेम फ़ाइलें, कीज़, डंप और पायरेसी के अनुरोध वर्जित हैं।

### PKP2NX को बढ़ने में मदद करें

- **Discord से जुड़ें**: इंस्टॉल में मदद, नए वर्ज़न की घोषणाएँ और बात करने के लिए दूसरे खिलाड़ी।
- **प्रोजेक्ट को स्टार दें**: GitHub पर इस पेज के ऊपर दाईं ओर ☆ Star बटन दबाएँ।
- **किसी दोस्त को बताएँ** जो Switch 1 पर Pokopia खेलता है: उसे [pkp2nx.com](https://pkp2nx.com/) भेजें।
- **अपना बनाया दिखाएँ**: PKP2NX पर चल रहे अपने द्वीप का स्क्रीनशॉट या क्लिप Discord में डालें।
- **टेस्ट रिज़ल्ट या बग रिपोर्ट भेजें** ([कैसे](https://pkp2nx.com/testing))। हर रिपोर्ट अगले वर्ज़न को बेहतर बनाती है।

## PKP1.3.2 में नया क्या है

PKP1.3.2 Switch पर (PKP2NX ऐप, **System → Updates**) या डेस्कटॉप ऐप से इंस्टॉल होता है,
कुछ भी फिर से बिल्ड करने की ज़रूरत नहीं। अभी भी PKP1.2.3 या उससे पुराने पर हैं? पहले
डेस्कटॉप ऐप से एक बार [PKP1.3 के स्टेप](#updating-to-pkp13) करें, ताकि आपका सेव बढ़ सके।

- **कम्युनिटी भाषा पैक:** RomFS मॉड के रूप में बना फ़ैन अनुवाद गेम के `langpack` फ़ोल्डर में कॉपी किया जा सकता है।
  PKP2NX कोई अनुवाद साथ नहीं देता। देखें [docs/language-packs.md](docs/language-packs.md)।
- **आपकी अपनी गिफ़्ट फ़ाइलों से Mystery Gift**, Online events चालू होने पर। PKP2NX में कोई गिफ़्ट नहीं है।
- **Copy to the console पहले डंप जाँचता है** और ऐसे डंप को मना कर देता है जिसकी कॉपी कभी पूरी नहीं हुई
  ([#2](../../issues/2))।
- **Testing टैब** ([#4](../../issues/4)): Learn all moves अब Jump, Dive और खाने के बूस्ट भी अनलॉक करता है;
  नई पंक्तियाँ **Unlock emotes and photo styles** और **Complete the catalog** (रेसिपी, Pokédex, हैबिटैट, कुकिंग)।
  पहले अपने सेव का बैकअप लें।
- दोनों ऐप में Discord सर्वर का **कम्युनिटी लिंक**।

PKP2NX डेवलपर्स ने इनमें से कुछ भी अभी तक कंसोल पर नहीं आज़माया है: खिलाड़ी इन्हें टेस्ट करते हैं।
अगर कुछ गड़बड़ हो, तो कृपया अपना लॉग भेजें।

पूरी सूची (अंग्रेज़ी में): [CHANGELOG.md](CHANGELOG.md#pkp132)।

<a id="updating-to-pkp13"></a>
## PKP1.3 पर अपडेट करना

PKP1.3 में आपका सेव 64 MiB पर रुकने के बजाय गेम की ज़रूरत के हिसाब से बढ़ सकता
है। भरने के बाद सेव फ़ेल होने की वजह यही थी ([#5](../../issues/5))। नए साइज़
इंस्टॉल किए गए टाइटल का हिस्सा हैं, इसलिए **टाइटल को एक बार फिर से बिल्ड करें
और दोबारा इंस्टॉल करें**। आपका सेव बना रहता है। फिर भी पहले **JKSV** से बैकअप
ले लें।

| आप इस्तेमाल करते हैं | यह करें |
|---|---|
| **डेस्कटॉप ऐप 1.2.3 या नया** (Windows, Linux, Mac) | ऐप खोलें और अपडेट स्वीकार करें। **Games → Pokopia** (PKP1.4-pre2 से **Dump**) खोलें, **title** बिल्ड करें (यह अधूरा दिखेगा), **Copy the title only** दबाएँ, फिर Switch पर अपने NSP इंस्टॉलर से `/switch/pkp2nx/install/Pokopia.nsp` इंस्टॉल करें। |
| **1.2.3 से पुराना डेस्कटॉप ऐप** | [Releases](../../releases/latest) से ऐप डाउनलोड करें, खोलें, फिर वही क़दम। |
| **सिर्फ़ Switch** (System → Updates) | यह बताता है कि इस अपडेट के लिए PC चाहिए: डेस्कटॉप ऐप वाले क़दम एक बार करें। बाद के अपडेट फिर से Switch पर इंस्टॉल होंगे। |
| **कमांड लाइन** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` और `push-game games/pokopia`, फिर टाइटल इंस्टॉल करें। |
| **PKP2NX पहली बार** | कुछ अलग नहीं: [क्विक स्टार्ट](#quick-start) सुधार वाला टाइटल ही बनाता है। |


## PKP1.3 में नया क्या है

- **आपका सेव बढ़ सकता है** जितना गेम को चाहिए (ऊपर देखें), और लोड और सेव करते
  समय कम मेमोरी लगती है।
- गेम की अपनी **Settings** में **Testing टैब** बना रहता है, **डिफ़ॉल्ट रूप से
  बंद**: इसे देखने के लिए **Testing features** चालू करें। Building time skip,
  Finish crafting now, Auto-stack, Weather, Text speed,
  Time of day, Faster walking, Complete item list, Learn all moves, Max
  friendship, Unlock emotes and photo styles, Complete the catalog, Longer days और Add an item। इस्तेमाल से पहले JKSV से बैकअप लें,
  और रिपोर्ट के साथ अपना लॉग (`/switch/pkp2nx/games/pokopia/logs/last.log`)
  भेजें।
- **सेव एडिटर:** मूव और रिएक्शन व्हील, Dive और खाने के बूस्ट, और कैटलॉग की
  अलग-अलग एंट्री अनलॉक करना।
- सुधार: Text speed, Faster walking और Longer days अब सही से बिल्ड और चालू होते
  हैं; Mac पर ffmpeg की पहचान ([#3](../../issues/3)); FTP कॉपी अब
  "File exists" पर नहीं रुकती।

पूरी सूची (अंग्रेज़ी में): [CHANGELOG.md](CHANGELOG.md#pkp13)।


### आपको क्या चाहिए

- Atmosphère, सिग्नेचर पैच और एक NSP इंस्टॉलर वाला Switch 1
- फ़र्मवेयर: PKP2NX का परीक्षण 22.5.0 पर हुआ है। 19.0.1 वाले जिस एक कंसोल पर हमने
  आज़माया, उस पर गेम शुरू नहीं हुआ
- गेम का आपका अपना डंप: उसके `exefs` और `romfs` फ़ोल्डर, या एक `.nup` फ़ाइल
- आपके कंसोल की कीज़ (`prod.keys`)
- Windows x64 वाला PC (बैकअप के तौर पर WSL2 में Linux), Linux, या Apple silicon वाला Mac
- SD कार्ड पर फ़ाइलें कॉपी करने का तरीक़ा: Switch पर कोई FTP ऐप, USB, या कार्ड
  रीडर
- ffmpeg, एक मुफ़्त प्रोग्राम जिससे ऐप Pokopia के वीडियो छोटे करता है:
  [वीडियो गाइड](docs/movies.md) देखें (लगभग 5 मिनट)। Windows पर PKP1.2.2 और
  नए वर्ज़न अपना ffmpeg साथ लाते हैं: वहाँ यह क़दम छोड़ दें।


<a id="quick-start"></a>
### क्विक स्टार्ट

1. डेस्कटॉप ऐप [Releases](../../releases/latest) या
   [इंस्टॉल गाइड](https://pkp2nx.com/install) से डाउनलोड करें:
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux) या
   `PKP2NX-macos-arm64.zip` (Apple silicon वाला Mac)। उसे खोलें (हर सिस्टम के
   नोट नीचे हैं)।
2. **Setup** में अपनी कीज़ वाली फ़ाइल चुनें।
3. **Console** में चुनें कि SD कार्ड तक कैसे पहुँचना है (FTP, USB या SD कार्ड
   फ़ोल्डर), और कनेक्शन टेस्ट करें।
4. **Games** (PKP1.4-pre2 से **Dump**) में अपना गेम खोलें और उसके क़दम पूरे करें: डंप चुनें, टाइटल बिल्ड
   करें, शेडर पैक और वीडियो पैक बिल्ड करें, सब कुछ कंसोल पर कॉपी करें। वीडियो
   पैक के लिए ffmpeg चाहिए: **[वीडियो गाइड](docs/movies.md)** बताती है कि उसे
   कैसे पाएँ (Windows पर PKP1.2.2 और नए वर्ज़न अपना साथ लाते हैं)।
5. Switch पर अपने NSP इंस्टॉलर से `/switch/pkp2nx/install/<Name>.nsp` इंस्टॉल
   करें (PKP1.2 से पहले के सेटअप पर, फ़ोल्डर का नाम बदलने तक
   `/switch/ounce2nx/install/`)। फिर होम स्क्रीन से गेम शुरू करें।

हर गेम की सेटिंग्स होमब्रू मेन्यू के **PKP2NX** ऐप में हैं; PKP1.2 से यही ऐप
बाद के अपडेट भी इंस्टॉल करता है (**System → Updates**)। कस्टम फ़र्मवेयर में
नए हैं? पहले **[शुरुआती लोगों के लिए पूरी सेटअप गाइड](docs/setup-guide.md)**
(अंग्रेज़ी में) पढ़ें। किसी एमुलेटर, PC वर्ज़न या दूसरे कंसोल से सेव लाने के
लिए: **[Moving your save](docs/save-transfer.md)**। फ़ाइलें ख़ुद कॉपी करने के
लिए: [docs/usage.md](docs/usage.md#copying-by-hand)।
समुदाय के भाषा पैक (प्रशंसकों के अनुवाद, PKP2NX ने परखे नहीं, शामिल नहीं):
[docs/language-packs.md](docs/language-packs.md) (अंग्रेज़ी में)।

<details>
<summary><strong>Windows के नोट</strong></summary>

1. [Releases](../../releases) से `PKP2NX-windows-x86_64.zip` डाउनलोड करें और
   उसे सिर्फ़ ASCII अक्षरों वाले आसान पाथ में निकालें (जैसे `C:\PKP2NX`; पाथ
   में स्पेस या हिंदी जैसे ग़ैर-ASCII अक्षर न हों)।
2. `bin\pkp2nx-gui.exe` चलाएँ। अगर Windows Defender SmartScreen बिना सिग्नेचर
   वाले ऐप की चेतावनी दे, तो **More info** -> **Run anyway** पर क्लिक करें।
3. **Console** में **FTP**, **USB (MTP)** या **SD कार्ड फ़ोल्डर** इस्तेमाल करें।

</details>

<details>
<summary><strong>WSL2 से Windows (बैकअप तरीक़ा)</strong></summary>

अगर Windows ऐप में दिक़्क़त हो, तो Ubuntu वाले WSL2 में Linux AppImage चलाएँ।

- विंडो के लिए OpenGL ड्राइवर चाहिए:
  `sudo apt install libgl1-mesa-dri`
- फ़ाइल चुनने वाली विंडो के लिए zenity चाहिए: `sudo apt install zenity`। उसके
  बिना आप पाथ टाइप करते हैं। `D:\switch\prod.keys` जैसा Windows पाथ भी चलता है।
- वीडियो को दोबारा एनकोड करने के लिए ffmpeg चाहिए: `sudo apt install ffmpeg` ([वीडियो गाइड](docs/movies.md))
- WSL2 को आपके PC की आधी मेमोरी मिलती है। अगर शेडर पैक बिल्ड करते समय मेमोरी
  कम पड़े, तो WSL Settings में WSL2 को ज़्यादा मेमोरी दें और `wsl --shutdown` से
  उसे दोबारा शुरू करें।
- अपना डंप Linux फ़ाइल सिस्टम में रखें, जैसे अपने होम फ़ोल्डर में। `/mnt/c` से
  पढ़ना धीमा है।
- USB कॉपी Linux पर टेस्ट की गई है, WSL2 में नहीं।

</details>

<details>
<summary><strong>Linux के नोट</strong></summary>

AppImage को एक बार चलने लायक़ बनाएँ, फिर उसे शुरू करें:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>macOS (Apple silicon) के नोट</strong></summary>

> macOS 13 या नए वाला Apple silicon Mac (arm64) चाहिए। जब GitHub के पास कोई
> ख़ाली Mac बिल्ड मशीन नहीं होती, तो Mac डाउनलोड Windows और Linux फ़ाइलों के
> थोड़ी देर बाद आ सकता है। असली Mac पर अभी तक किसी ने रिपोर्ट नहीं दी है:
> रिपोर्ट का स्वागत है।

1. [Releases](../../releases) से `PKP2NX-macos-arm64.zip` डाउनलोड करें और
   अनज़िप करें (`PKP2NX.app` `~/Downloads` या `/Applications` में होगा)।
2. ऐप पर सिर्फ़ ad-hoc सिग्नेचर है, इसलिए पहली बार खोलने से पहले Terminal में
   एक बार macOS का क्वारंटीन हटाएँ:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(अगर आपने `PKP2NX.app` को `/Applications` में रखा है, तो इसकी जगह
   `xattr -cr /Applications/PKP2NX.app` चलाएँ।)*
3. `PKP2NX.app` खोलें। **Console** में **FTP** या **SD कार्ड फ़ोल्डर**
   इस्तेमाल करें (macOS में USB कॉपी के लिए MTP ड्राइवर पहले से नहीं होता)।

</details>


## FAQ

**PKP2NX को अपडेट कैसे करूँ?**
होमब्रू मेन्यू में PKP2NX ऐप खोलें, फिर **System → Updates**। यह PC के बिना
साइन किए हुए अपडेट इंस्टॉल करता है। अगर आप PKP1.1 से आ रहे हैं, तो पहले
डेस्कटॉप ऐप से एक बार PKP1.2 इंस्टॉल करें। **PKP1.3 अपवाद है:** टाइटल फिर से
बिल्ड करने के लिए इसे एक बार डेस्कटॉप ऐप चाहिए
([PKP1.3 पर अपडेट करना](#updating-to-pkp13))।

**क्या PKP1.3 के लिए मुझे कुछ करना होगा?**
हाँ, एक बार: डेस्कटॉप ऐप से टाइटल फिर से बिल्ड करें और दोबारा इंस्टॉल करें,
ताकि आपका सेव 64 MiB से आगे बढ़ सके। आपका सेव बना रहता है। हर सेटअप के क़दम:
[PKP1.3 पर अपडेट करना](#updating-to-pkp13)।

**मेरा सेव "not enough free storage space" के साथ फ़ेल हो गया।**
यह वही 64 MiB की सीमा है जिसे PKP1.3 हटाता है ([#5](../../issues/5))। JKSV
से बैकअप लें, फिर ऊपर बताए अनुसार अपडेट करें और टाइटल फिर से बिल्ड करें।

**अपडेट के बाद चीज़ें बिगड़ गईं। वापस कैसे जाऊँ?**
**System → Updates → Undo last update** पिछली फ़ाइलें वापस रख देता है, जब तक
आप **Keep this update** नहीं दबाते। अगर सेटिंग्स ऐप खुलता ही नहीं, तो होमब्रू
मेन्यू में अलग **PKP2NX Rescue** ऐप खोलें।

**गेम काली स्क्रीन दिखाकर Home मेन्यू पर लौट जाता है।**
PKP1.2.1 से, SD कार्ड पर गेम फ़ाइलें न होने पर Switch आपको बताता है: डेस्कटॉप
ऐप में **Copy to the console** फिर से चलाएँ। अगर स्क्रीन बस काली रहती है, तो
कंसोल पर अभी शेडर पैक नहीं है: उसे बिल्ड करके कॉपी करें।

**गेम की घड़ी या कोई इवेंट कुछ घंटे आगे-पीछे शुरू होता है।**
Mods मेन्यू के Time टैब में **Time zone** वाली लाइन को अपने कंसोल के टाइम
ज़ोन पर सेट करें (PKP1.2 और नए)।

**क्या यह डॉक में चलता है? OLED पर?**
दोनों टेस्ट नहीं हुए हैं। इसे Switch V1 और Switch Lite पर हैंडहेल्ड मोड में
टेस्ट किया गया है।

**क्या यह स्टॉक फ़र्मवेयर पर चलता है?**
नहीं। गेम बिना सिग्नेचर वाले NSP के रूप में इंस्टॉल होता है, जिसके लिए
सिग्नेचर पैच वाला Atmosphère चाहिए।

**मुझे अपने कंसोल की कीज़ क्यों चाहिए?**
सिर्फ़ आपके PC पर टाइटल (NSP) पैक करने के लिए। अपनी कीज़ कभी किसी से शेयर न
करें।

**गेम, कीज़ या डंप कहाँ मिलेंगे?**
यहाँ नहीं। सिर्फ़ उन्हीं गेम के डंप इस्तेमाल करें जो आपके पास हैं, अपने ही
कंसोल पर। गेम फ़ाइलें, कीज़ या डंप माँगने वाले अनुरोध बंद कर दिए जाते हैं।

**PKPal क्या है, और क्या यह PKP2NX के साथ काम करता है?**
PKPal उसी डेवलपर का एक अलग प्रोजेक्ट है, जो Linux, Android, Windows और macOS के
लिए है। दोनों साथ काम करते हैं: PKPal, PKP2NX के सामान्य सेव को सपोर्ट करता है
(पहले अपने सेव का बैकअप लें), और PKP1.4-pre1 और PKPal 1.0.0-pre1 से आप घर के
नेटवर्क पर Link Play से एक-दूसरे के यहाँ जा सकते हैं। इसे डेवलपमेंट बिल्ड के साथ
Switch V1 और Android फ़ोन के बीच दोनों दिशाओं में टेस्ट किया गया है। आपको सिर्फ़
वही चाहिए जो आपके खेलने वाले डिवाइस के लिए है। PKPal किस पर आधारित है, और उसकी
वेबसाइट: [मदद पेज पर PKPal](https://pkp2nx.com/help#faq-14-pkpal) (अंग्रेज़ी में)।

और जवाब: [वेबसाइट पर मदद और FAQ](https://pkp2nx.com/help) और
[docs/faq.md](docs/faq.md) (अंग्रेज़ी में)।


## क़ानूनी जानकारी

सिर्फ़ उन्हीं गेम के डंप इस्तेमाल करें जो आपके पास हैं, अपने ही कंसोल पर।

PKP2NX में कोई गेम फ़ाइल, की, सर्टिफ़िकेट या Nintendo का कोड नहीं है। आपकी कीज़
आपके PC पर ही रहती हैं और सिर्फ़ टाइटल पैक करने में इस्तेमाल होती हैं। आप अपने
डंप से जो बनाते हैं (टाइटल, शेडर पैक, वीडियो पैक) उसमें गेम का डेटा होता है,
इसलिए उसे शेयर न करें।

अपने ख़ुद के Cloud Islands का सपोर्ट सिर्फ़ आपके अपने हार्डवेयर पर, निजी लोकल
नेटवर्क में खेलने के लिए है; यह Nintendo की आधिकारिक ऑनलाइन सेवाओं से नहीं
जुड़ता और कंसोल बैन से नहीं बचाता। emuMMC पर Nintendo के सर्वर ब्लॉक रखें
(`127.0.0.1 *nintendo*`)।

गेम, कीज़ या डंप पाने के बारे में सवाल बंद कर दिए जाएँगे।

PKP2NX एक स्वतंत्र प्रोजेक्ट है। इसका Nintendo, Creatures Inc., GAME FREAK
inc. या The Pokémon Company से कोई संबंध नहीं है, और न ही उनका समर्थन या
प्रायोजन है। Nintendo Switch, Nintendo का ट्रेडमार्क है। Pokémon, Pokopia और
दूसरे गेम और कंपनियों के नाम अपने-अपने मालिकों के ट्रेडमार्क हैं; यहाँ उनका
इस्तेमाल सिर्फ़ यह बताने के लिए है कि PKP2NX किन गेम के साथ चलता है। स्क्रीनशॉट
में PKP2NX की अपनी सेटिंग्स स्क्रीन हैं, जो एक ओपन-सोर्स फ़ॉन्ट से बनी हैं; उनमें
गेम की कोई आर्ट नहीं है।
