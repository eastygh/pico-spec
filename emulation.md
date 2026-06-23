# Эмуляция — pico-spec

Документ описывает, **что и как эмулирует** pico-spec — ZX Spectrum-эмулятор для
Raspberry Pi Pico (RP2040 / RP2350), портированный из
[ESPectrum](https://github.com/EremusOne/ESPectrum).

## Эмулируемые машины

| Машина | Флаг режима | Особенности |
|--------|-------------|-------------|
| ZX Spectrum 48K | — | Классическая ULA, contention |
| ZX Spectrum 128K | `is128` | Банкинг памяти, AY-3-8912 |
| Pentagon 128/512/1024K | `isPentagon` | Без contention, своя развёртка, до 1024K через PSRAM |
| Byte (Байт) | `isByte` | Советский клон; звук через КР580ВИ53 (PIT 8253) |
| Profi | `isProfi` | Режим DS80, RTC (Mr Gluk), 80-колоночный текст |
| ALF TV Game | `isALF` | Игровая приставка на Z80 |

Флаги — статические члены `Z80Ops::` (см. `AGENTS.md`, раздел Conventions).

## CPU — Z80

- Ядро: **Z80 by J.L. Sánchez** (`src/Z80_JLS/`, реализация опкодов `src/Z80_JLS.cpp`).
- **100% потактовая точность**, включая недокументированные опкоды и все префиксы
  (CB, DD, FD, ED, DD CB, FD CB).
- Тактовая 3.5 МГц; цикл исполнения и подсчёт тактов на кадр — в `src/CPU.cpp`.
- **Contention** (борьба ULA за шину) — потактовая для Spectrum 48/128, отключена для Pentagon.

## Память

- Файл: `src/MemESP.cpp`. Страницы по 16K, ROM-пейджинг, contention.
- Банкинг 128K через порт `0x7FFD`, расширенный — `0xDFFD` (Pentagon 512/1024K, Profi).
- **Виртуальная память через SPI PSRAM** для моделей >128K (Pentagon 512/1024K, Мурмузавр —
  до 32 МБ). Драйвер `drivers/psram`.
- На **RP2040 (ZERO)** PSRAM нет → только 48/128K; жёсткие ограничения SRAM (см. `CLAUDE.md`,
  «RP2040 Memory Constraints»).

## Видео / ULA

- Файл: `src/Video.cpp`. Рендер border, экрана, floating bus, snow-эффекта.
- Мультиколор-эффекты, gigascreen (на RP2350), ULA+ палитра, дизеринг (Bayer 2×2).
- Вывод выбирается на этапе сборки: `VGA_HDMI` (VGA+HDMI через PIO), `TFT` (ST7789/ILI9341),
  `TV`/`SOFTTV` (композит). См. драйверы в `drivers/`.
- Profi **DS80** — 80-колоночный режим (быстрый путь пар-свопа в HDMI-ISR).

## Звук

Микшируется по-кадрово в `audioBuffer_L[]` / `audioBuffer_R[]` (`src/ESPectrum.cpp`):

1. **Бипер** (порт `0xFE`) — оверсэмпл в `overSamplebuf[]`, затем даунсэмпл.
2. **AY-3-8912** (`src/AySound.cpp`, на базе ayemu) — 3 канала PSG, TurboSound (двойной AY).
3. **КР580ВИ53 / Intel 8253 PIT** — 3-канальный квадратный синтез для Byte
   (`pitGenSound()`, порты `0x8E/0xAE/0xCE` данные, `0xEE` управление).
4. **Covox** — DAC через порт `0xFB` или `0xDD`, в `audioBufferCovox[]`.
5. **SAA1099** (`src/SAASound.cpp`) — см. ниже, отдельный раздел.
6. **General Sound** (`src/GS/`) — звуковой сопроцессор (свой Z80 + ROM).

Финальный микс клампится в 0–255 и отдаётся через `pwm_audio_write()` (драйверы PWM / I2S /
PCM5122 / HDMI-аудио — выбор в `src/pwm_audio.cpp`).

### SAA1099 (Filokraft / Game Blaster-подобный PSG)

Реализация на базе **stripwax/SAASound** (Dave Hooper), сверена с реальным SAA1099P
(детали модели микширования, огибающих, шума и тонов — в `CLAUDE.md`, раздел
«SAA1099 Emulation Key Findings»). Ключевое: огибающая применяется только к каналам 2 и 5;
тоновая частота `period = max(511 - freq, 1)`; шум — 18-битный Galois LFSR.

## Периферия и I/O

Файл `src/Ports.cpp` (структуры в `Ports.h`):

- **ULA** — порт `0xFE` (бордер, бипер, чтение клавиатуры/Kempston).
- **Kempston** джойстик; **NES**-геймпад (`drivers/nespad`, через сдвиговый регистр).
- **WD1793** — контроллер дисковода Beta Disk (`src/wd1793.cpp`), образы TRD/SCL.
- **MB-02+** — альтернативный FDD-контроллер.
- **IDE/HDD** (Profi), **DivMMC** (на RP2350).
- **RTC MC146818** (Pentagon Mr Gluk TimeKeeper, RP2350-only) — `src/RTC.cpp`, порты
  `0xDFF7`/`0xBFF7`; время через SNTP по ZiFi. Подробности — в `CLAUDE.md`, раздел «RTC / Time».
- **ZiFi NIC** — ESP-01S Wi-Fi (`src/ZiFi*`), 16550 UART-окно + FIFO-API.

## Носители / форматы

- **Лента**: TAP / TZX — загрузка и сохранение (`src/Tape.cpp`).
- **Снапшоты**: SNA / Z80 (`src/Snapshot.cpp`).
- **Диски**: TRD / SCL (Beta Disk), образы через FatFS на SD (`src/FileUtils.cpp`,
  `drivers/fatfs`, `drivers/sdcard`).
- **Конфигурация**: персистентно на SD (`src/Config.cpp`).

## Многоядерность и горячие пути

- `src/main.cpp` — точка входа, инициализация железа, диспатч на два ядра.
- **core0** — эмуляция (Z80, порты, звук-микс), **core1** — видеовывод (PIO/DMA ISR).
- Горячие функции помечены `IRAM_ATTR` / `__not_in_flash_func()` — исполняются из RAM.

## Сборка и платы

- CMake + Pico SDK 2.2.0, ARM GCC 14.2, C++17 / C11, bare-metal (без ОС).
- Платы: Murmulator 1.x (default), `MURM2`, `PICO_PC`, `PICO_DV`, `ZERO` (RP2040),
  `ZERO2` (RP2350). Карта GPIO по каждой плате — в `CLAUDE.md`, раздел «GPIO Map».
- Выход сборки: `bin/<Type>/*.uf2`, прошивается как USB mass-storage.

---

См. также: `AGENTS.md` (карта исходников и соглашения), `CLAUDE.md` (детали SAA1099, RTC,
ограничения памяти RP2040, карта GPIO).
