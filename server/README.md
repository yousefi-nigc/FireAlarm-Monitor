# سرور و داشبورد — نسخه نمایشی با شبیه‌ساز

ThingsBoard (نسخه Community) روی کامپیوتر خودتان با Docker، به همراه یک شبیه‌ساز که 100 ساختمان
گاز استان تهران را شبیه‌سازی می‌کند. هدف: نمایش زنده سامانه پیش از ساخت برد، و ثابت کردن
[قالب پیام‌ها](../docs/04-message-format.md).

> داده‌های `simulator/buildings.csv` **ساختگی** هستند (نام و مختصات تقریبی بر اساس شهرستان‌ها).
> بعد از بازدیدها، این فایل با داده‌های واقعی فرم بازدید جایگزین می‌شود.

## نصب روی سرور یک شرکت (شبکه داخلی بدون اینترنت)

راهنمای کامل: [docs/07-server-install.md](../docs/07-server-install.md). خلاصه: روی کامپیوتری که اینترنت دارد
`server\windows\make-offline-bundle.ps1` بسته ZIP (حدود 900MB) را می‌سازد؛ روی سرور شرکت باز و
`server\windows\install-all.ps1` اجرا می‌شود (همه شش مرحله، بدون اینترنت). ساختمان‌ها: `add-building.ps1 -Code ...`.

## راه‌اندازی بدون Docker (ویندوز) — پیشنهادی

اسکریپت `windows/install-server.ps1` همه‌چیز را نصب می‌کند: Java 17، Python، PostgreSQL 16، ThingsBoard 3.9.1 به‌صورت
سرویس ویندوز، قانون‌های Firewall (پورت 8080 و 1883 فقط از شبکه محلی)، پروفایل FAM-GW و قواعد هشدار، داشبورد،
و دستگاه **TEH-LAB** برای برد آزمایشی؛ در پایان IP لپ‌تاپ و Access Token را برای صفحه وب برد چاپ می‌کند.
آنچه نصب است را دوباره نصب نمی‌کند، پس می‌شود چند بار اجرا کرد.

PowerShell را **Run as administrator** باز کنید و:

```
cd G:\FireAlarm-Monitor
powershell -ExecutionPolicy Bypass -File server\windows\install-server.ps1
```

- اگر دانلود یکی از فایل‌ها مسدود بود، اسکریپت نام و آدرس آن را می‌گوید؛ فایل را از راه دیگری بگیرید، در
  `server\windows\downloads\` با همان نام بگذارید و اسکریپت را دوباره اجرا کنید.
- رمز PostgreSQL تصادفی ساخته و در `C:\ProgramData\FireAlarm-Monitor\` (فقط مدیر) نگه داشته می‌شود.
- نام دستگاه دیگر: `-Device TEH-LAB2`. از TEH-001 تا TEH-100 استفاده نکنید (مال شبیه‌ساز است).
- آزموده روی Windows Server 2022 (1405/09): پیام `fire=1` از TEH-LAB هشدار CRITICAL ساخت و `fire=0` آن را پاک کرد.

### محکم‌کاری امنیتی (بعد از TLS)

```
powershell -ExecutionPolicy Bypass -File server\windows\harden.ps1
```

رمزهای `tenant@thingsboard.org` و `sysadmin@thingsboard.org` را به رمزهای تصادفی عوض می‌کند (یک بار نمایش داده و در
`C:\ProgramData\FireAlarm-Monitor\thingsboard_logins.txt` فقط برای مدیر نگه داشته می‌شود؛ اسکریپت‌های دیگر از همین‌جا
می‌خوانند)، داده‌های نمایشی ThingsBoard (Customer A/B/C، دستگاه‌ها و داشبورد Thermostats) را پاک می‌کند، و MQTT بدون
رمزنگاری (1883) را فقط برای خود همین کامپیوتر (شبیه‌ساز) باز می‌گذارد؛ بردها فقط با TLS (8883) وصل می‌شوند.

### حساب اپراتورهای اتاق کنترل

```
powershell -ExecutionPolicy Bypass -File server\windows\operators.ps1 -Add op1@fam.local -Name "Ali Ahmadi"
powershell -ExecutionPolicy Bypass -File server\windows\operators.ps1 -List
powershell -ExecutionPolicy Bypass -File server\windows\operators.ps1 -Remove op1@fam.local
```

اپراتورها کاربران مشتری «اتاق کنترل» هستند: با ورود، مستقیم داشبورد را می‌بینند و می‌توانند هشدارها را تأیید (Ack) یا
پاک کنند، ولی دستگاه، قواعد هشدار و تنظیمات را نه می‌بینند و نه تغییر می‌دهند. ایمیل فقط نام کاربری است (ایمیلی
فرستاده نمی‌شود)؛ رمز یک بار نمایش داده می‌شود. همه دستگاه‌های FAM-GW و داشبورد خودکار به اتاق کنترل داده می‌شوند
(`-Sync`؛ `setup_thingsboard.py` هم بعد از ساخت دستگاه این کار را می‌کند). هشدارهایی که **پیش از** ساخت اتاق کنترل
ایجاد شده‌اند برای اپراتور دیده نمی‌شوند؛ هشدارهای بعدی دیده می‌شوند.

### HTTPS برای داشبورد

```
powershell -ExecutionPolicy Bypass -File server\windows\setup-https.ps1
```

بعد از `setup-tls.ps1`: ThingsBoard روی همان پورت 8080 با **https** کار می‌کند (همان گواهی `fam-server`)، CA در
گواهی‌های مورد اعتماد همین کامپیوتر نصب می‌شود و یک نسخه برای کامپیوترهای اپراتورها در
`C:\Users\Public\Documents\FAM-CA.crt` گذاشته می‌شود (روی هر کامپیوتر اپراتور یک بار: دوبار کلیک ← Install Certificate ←
Local Machine ← Trusted Root Certification Authorities). آدرس: `https://<IP سرور>:8080`. همه اسکریپت‌ها هر دو حالت
http و https را خودشان تشخیص می‌دهند (`fam-common.ps1`).

### پشتیبان‌گیری خودکار

```
powershell -ExecutionPolicy Bypass -File server\windows\setup-backup.ps1 -Destination D:\FAM-Backup
```

هر شب ساعت 02:30 (با `-At` قابل تغییر؛ اگر کامپیوتر خاموش بود، اولین بار که روشن شود) یک فایل
`FAM-backup-<تاریخ>.zip` می‌سازد: کل پایگاه داده ThingsBoard، تنظیمات ThingsBoard، گواهی‌ها و کلیدهای TLS و رمزها.
پوشه فقط برای مدیر خواناست؛ پشتیبان‌های قدیمی‌تر از 14 روز پاک می‌شوند (همیشه 3 تای آخر می‌مانند)؛ گزارش در
`backup.log`. **یک نسخه را گاه‌به‌گاه روی دیسک دیگری (USB یا کامپیوتر دیگر) کپی کنید.**

بازگردانی (پایگاه داده فعلی جایگزین می‌شود؛ تأیید با تایپ YES):

```
powershell -ExecutionPolicy Bypass -File server\windows\restore-backup.ps1 -Backup D:\FAM-Backup\FAM-backup-....zip
```

روی کامپیوتر نو: `install-server.ps1` ← `restore-backup.ps1` ← `setup-tls.ps1` (همان CA قبلی، پس بردها فریمور نو
نمی‌خواهند) ← `enable-ntp.ps1` و `harden.ps1` ← IP سرور جدید در صفحه وب بردها.
آزموده روی Windows Server 2022: پشتیبان 27.5MB در 17 ثانیه؛ بازگردانی در 96 ثانیه، دستگاهی که بعد از پشتیبان ساخته
شده بود حذف شد و بقیه سالم برگشت.

### سرور ساعت (NTP) برای بردها

اگر مودم یا شبکه سرور ساعت ندارد، همین کامپیوتر می‌تواند سرور ساعت بردها باشد (سرویس Windows Time؛ پورت UDP 123
فقط از شبکه محلی). در PowerShell با **Run as administrator**:

```
powershell -ExecutionPolicy Bypass -File server\windows\enable-ntp.ps1
```

بعد در صفحه وب برد، «سرور زمان (NTP)» را IP همین کامپیوتر بگذارید؛ در لاگ برد `time synchronised` می‌آید و
زمان رویدادها (از جمله رویدادهای زمان قطع شبکه) زمان واقعی وقوع است، نه زمان رسیدن به سرور.

## راه‌اندازی با Docker (یک بار)

پیش‌نیاز: Docker Desktop در حال اجرا، و Python 3 با بسته‌های `paho-mqtt` و `requests`:

```
python -m pip install paho-mqtt==2.1.0 requests
```

1. سرور را بالا بیاورید (بار اول چند دقیقه طول می‌کشد):
   ```
   cd G:\FireAlarm-Monitor\server
   docker compose up -d
   ```
2. پروفایل، قواعد هشدار، Gateway شبیه‌ساز و داشبورد را بسازید:
   ```
   python simulator\setup_thingsboard.py
   ```
3. شبیه‌ساز را اجرا کنید (پنجره را باز بگذارید):
   ```
   python simulator\simulator.py
   ```
4. در مرورگر: **http://localhost:8080** و ورود با حساب نمایشی Tenant
   (`tenant@thingsboard.org` / `tenant`). از منوی Dashboards، داشبورد **پایش پنل‌های اعلام حریق** را باز کنید.

> رمزهای پیش‌فرض ThingsBoard را پیش از نصب در شبکه شرکت حتماً عوض کنید.

## سناریوی نمایشی

شبیه‌ساز در چند دقیقه اول این رویدادها را به ترتیب نشان می‌دهد، و بعد رویدادهای تصادفی کم‌تکرار:

| زمان | ساختمان | رویداد |
|---|---|---|
| 40 ثانیه | TEH-007 | خرابی پنل (Fault) |
| 70 ثانیه | TEH-052 | قطع برق AC |
| 90 ثانیه | TEH-018 | **آتش‌سوزی** + فعال شدن زون 5 |
| 110 ثانیه | TEH-081 | قطع ارتباط (حدود 2 تا 5 دقیقه) |
| 150 ثانیه | TEH-033 | ضعف باتری و افت ولتاژ به 21.2V |
| 200 ثانیه | TEH-018 | پایان آلارم حریق |
| 240 و 260 ثانیه | TEH-007، TEH-052 | رفع خرابی و برگشت برق |

گزینه‌ها: `--calm` (فقط Heartbeat، بدون رویداد تصادفی) و `--speed 5` (رویدادهای تصادفی 5 برابر بیشتر).

## فریمور در داشبورد

- جدول «وضعیت ساختمان‌ها» دو ستون دارد: **نسخه فریمور** (`current_fw_version`) و **به‌روزرسانی**
  (`fw_state`: آبی در حال دانلود، نارنجی در حال نصب، سبز UPDATED، قرمز FAILED).
- اگر به‌روزرسانی یک برد `FAILED` شود، هشدار «به‌روزرسانی فریمور ناموفق» (WARNING) ساخته می‌شود و در
  کاشی «هشدارهای جزئی» شمرده می‌شود.

## آزمون OTA بدون برد

اسکریپت `simulator/ota_test.py` نقش یک برد (دستگاه `TEH-OTA`) را بازی می‌کند و **دقیقاً همان مراحل
فریمور** (`firmware/app/ota.c`) را با ThingsBoard واقعی اجرا می‌کند: بارگذاری بسته فریمور، اعلام
ThingsBoard، دانلود تکه‌های 1KB، بررسی اندازه، CRC32، عنوان و جدول وقفه، و گزارش `fw_state`.

```
python simulator\ota_test.py
python simulator\ota_test.py --bin ..\firmware\cubemx\Projects\MDK-ARM\FAM-GW\FAM-GW.bin --version 0.1.1
```

نتیجه آزمون روی ThingsBoard 3.9.1 (1405/08/27):

| آزمون | نتیجه |
|---|---|
| تصویر ساختگی 50KB | PASS — 50 تکه در 2.3 ثانیه |
| فایل واقعی `FAM-GW.bin` (71KB) | PASS — 70 تکه در 3.3 ثانیه |
| ترتیب بایت CRC32 | ThingsBoard آن را **Little-endian** می‌فرستد (`a861a9f1` برای `0xF1A961A8`)؛ فریمور هر دو ترتیب را می‌پذیرد |

> دستگاه `TEH-OTA` فقط برای آزمون است و بدون مختصات روی نقشه دیده نمی‌شود؛ می‌توانید آن را از
> Entities → Devices پاک کنید. بسته‌های آزمایشی هم در Advanced features → OTA updates می‌مانند.

## رمزنگاری (TLS)

ThingsBoard علاوه بر 1883، **MQTT روی TLS** را روی پورت **8883** دارد.

**روی ویندوز (نصب بدون Docker) — پیشنهادی:** در PowerShell با **Run as administrator**:

```
powershell -ExecutionPolicy Bypass -File server\windows\setup-tls.ps1
```

CA خصوصی و گواهی `fam-server` را با OpenSSL خود Git می‌سازد (کلیدها فقط در
`C:\ProgramData\FireAlarm-Monitor\tls`، فقط مدیر)، TLS را در ThingsBoard روشن می‌کند (پورت 8883، Firewall فقط شبکه
محلی)، فایل `firmware/app/fam_ca_cert_local.h` را می‌سازد (در Git نیست؛ فریموری که روی همین کامپیوتر Build شود به این
CA اعتماد می‌کند — در لاگ برد: `TLS: trusting the CA of the server PC ...`) و با `tls_test.py` اتصال را مثل برد
آزمایش می‌کند. بعد: Rebuild در Keil، و در صفحه وب برد پورت 8883 و تیک TLS. از `ca.key` یک نسخه امن و آفلاین نگه دارید.

**ساخت گواهی‌ها با Git Bash** (روش قدیمی، برای سرور Docker):

```
cd G:\FireAlarm-Monitor\server\tls
bash make_certs.sh 10.20.30.40          # IP سرور (اختیاری، چند تا هم می‌شود)
```

| فایل | محتوا | نگهداری |
|---|---|---|
| `ca.pem` | گواهی CA داخلی | عمومی؛ داخل فریمور |
| `ca.key` | کلید خصوصی CA | **محرمانه** — جایی امن و آفلاین؛ هرگز در Git |
| `server.pem` | گواهی سرور (نام `fam-server`) + CA | روی سرور |
| `server.key` | کلید خصوصی سرور | **محرمانه** — فقط روی سرور؛ هرگز در Git |

`make_certs.sh` اگر `ca.key` موجود باشد CA جدید نمی‌سازد و فقط گواهی سرور را تازه می‌کند؛ پس با
عوض شدن IP سرور، بردها نیازی به فریمور جدید ندارند.

**آزمون:** `python tls\tls_test.py` همان تنظیمات برد (TLS 1.2، همان مجموعه رمز، نام `fam-server`،
CA داخلی) را امتحان می‌کند. نتیجه روی ThingsBoard 3.9.1:

```
handshake OK: TLSv1.2, ECDHE-ECDSA-AES128-GCM-SHA256, server CN fam-server
unknown CA rejected: OK
MQTT over TLS: connected and published OK
RESULT: PASS
```

> در نصب نهایی، پورت **1883 را ببندید** (خطش را از `docker-compose.yml` بردارید) تا فقط اتصال رمزنگاری‌شده ممکن باشد.

## نکته برای نصب در شبکه شرکت

- نقشه داشبورد از کاشی‌های **OpenStreetMap** استفاده می‌کند که **اینترنت لازم دارد**. در شبکه داخلی
  بدون اینترنت، باید یک سرور کاشی آفلاین (مثلاً TileServer GL با فایل نقشه ایران) یا ویجت
  Image Map با تصویر نقشه استان جایگزین شود.
- در حالت Gateway، تا وقتی خود Gateway وصل است ThingsBoard همه ساختمان‌ها را «فعال» می‌داند؛
  برای همین شبیه‌ساز هنگام قطع یک ساختمان پیام `v1/gateway/disconnect` می‌فرستد. بردهای واقعی
  هر کدام اتصال MQTT خودشان را دارند و این مشکل را ندارند.

## توقف

```
docker compose down
```
داده‌ها در Volume های Docker می‌مانند. برای پاک کردن کامل: `docker compose down -v`
