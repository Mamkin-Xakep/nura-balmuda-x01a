# Detailed notes: звук SM7250 / Linux 7.3-rc7 (только исследование)

Источники (только чтение):
- ядро: `/root/ksu-balmuda/linux-v7.3` (Makefile: VERSION 7, PATCHLEVEL 3, EXTRAVERSION -rc7)
- конфиг: `/root/ksu-balmuda/out-mizuki/.config`
- стоковое дерево: `/root/ksu-balmuda/x01a-stock/running.dts`
- вендорские модули: `/root/work/fw/ext_vendor/lib/modules/audio_*.ko`
- DTS: `arch/arm64/boot/dts/qcom/sm7250.dtsi`, `sm7250-kc-mizuki04.dts`,
  `sm7250-kc-mizuki04-x01a.dtsi`, `kodiak.dtsi`, `sm7225-fairphone-fp4.dts`

Ничего не изменялось на сервере; DTS не создавался.

## 1. Имена CONFIG в 7.3 (проверено по Kconfig/Makefile)

| Тема | Есть в 7.3 | Нет / другое имя |
|---|---|---|
| SoundWire | `CONFIG_SOUNDWIRE`, `CONFIG_SOUNDWIRE_QCOM`, `CONFIG_SOUNDWIRE_AMD/CADENCE/INTEL/GENERIC_ALLOCATION`, `CONFIG_REGMAP_SOUNDWIRE` | — |
| Qualcomm ASoC | `CONFIG_SND_SOC_QCOM`, `CONFIG_SND_SOC_QCOM_COMMON`, `CONFIG_SND_SOC_QCOM_SDW`, `CONFIG_SND_SOC_QCOM_OFFLOAD_UTILS` | **`CONFIG_SND_SOC_QCOM_AUDIO_*` не существует** |
| APR | `CONFIG_QCOM_APR` (`drivers/soc/qcom/Kconfig:254`, depends RPMSG/NET) | **`CONFIG_SND_SOC_QCOM_APR` не существует** |
| Q6/DSP | `CONFIG_SND_SOC_QDSP6` и hidden-подопции: `_COMMON,_CORE,_AFE,_AFE_DAI,_AFE_CLOCKS,_ADM,_ROUTING,_ASM,_ASM_DAI,_APM_DAI,_APM_LPASS_DAI,_APM,_PRM_LPASS_CLOCKS,_PRM,_USB` | **`CONFIG_SND_SOC_Q6*`, `CONFIG_SND_SOC_QDSP6_APR` не существуют** |
| LPASS CPU | `CONFIG_SND_SOC_LPASS_CPU,_HDMI,_PLATFORM,_CDC_DMA,_IPQ806X,_APQ8016,_SC7180,_SC7280` | — |
| LPASS macros | `CONFIG_SND_SOC_LPASS_MACRO_COMMON,_RX_MACRO,_TX_MACRO,_VA_MACRO,_WSA_MACRO` | — |
| WCD938x | `CONFIG_SND_SOC_WCD938X_SDW` (visible), `CONFIG_SND_SOC_WCD938X` (hidden, depends on _SDW), `CONFIG_SND_SOC_WCD_MBHC` (hidden), `CONFIG_SND_SOC_WCD_CLASSH`, `CONFIG_SND_SOC_WCD_COMMON` | **`CONFIG_SND_SOC_WCD_CLSH_V2` не существует** (аналог — `WCD_CLASSH`) |
| Усилитель | `CONFIG_SND_SOC_TFA9874`, `_TFA9879`, `_TFA989X` | **TFA98xx / TFA9888 в mainline нет**; `nxp,tfa98xx` из стока не матчится |
| Clock | `CONFIG_CLK_GFM_LPASS_SM8250`, `CONFIG_SC_LPASSCC_7280`, `CONFIG_SC_LPASS_CORECC_7280`, `CONFIG_SC_LPASS_CORECC_7180`, `CONFIG_SC_LPASSCC_8280XP`, `CONFIG_SM_LPASSCC_6115`, `CONFIG_SDM_LPASSCC_845` | **`CONFIG_LPASSAUDIOCC_SM7250` / `lpassaudiocc-sm7250` в mainline нет** |

Зависимости WCD938x (Kconfig):
`SND_SOC_WCD938X_SDW` → select `SND_SOC_WCD938X`, `SND_SOC_WCD_MBHC`, `REGMAP_IRQ`, `REGMAP_SOUNDWIRE`; depends SOUNDWIRE.
`SND_SOC_WCD938X` → select `WCD_CLASSH`, `WCD_COMMON`, `MULTIPLEXER`.
`SND_SOC_QDSP6` → depends `QCOM_APR`, `COMMON_CLK`; select весь QDSP6-набор + `SND_SOC_TOPOLOGY`.

## 2. Состояние out-mizuki/.config

Практически всё уже `=m`: SOUNDWIRE(+QCOM), SND_SOC_QCOM(+COMMON,+SDW),
SND_SOC_QDSP6 и все его select, QCOM_APR, все LPASS_CPU и все LPASS macro,
WCD938X(+SDW)/MBHC/CLASSH/COMMON, SND_SOC_SM8250, SND_SOC_SC7280,
CLK_GFM_LPASS_SM8250, SC_LPASS_CORECC_7280, SC_LPASSCC_7280, SND_SOC, I2C=y,
REGMAP_I2C=y.

Единственное, что реально выключено: `# CONFIG_SND_SOC_TFA9874 is not set`
(а также TFA9879/TFA989X, но они не нужны).

**Вывод:** конфиг не является причиной `no soundcards`. В
`sm7250-kc-mizuki04-x01a.dtsi` (строки ~352-358) стоят
`&speaker_amp { status = "disabled"; }` и `&sound { status = "disabled"; }`;
там же комментарий: gpio49-52 заняты QuickLogic EOS S3, поэтому `pri_mi2s`
в `&sound` оставить включённым нельзя. Это DTS-задача другого агента.

Готовый вызов `scripts/config` — в `kernel-config-audio.txt`. Минимальный:
`"$K/scripts/config" --file "$OUT/.config" --module SND_SOC_TFA9874`
(после него уже есть `make ... olddefconfig` в build-direct-linux.sh).

## 3. LPASS clock/power на SM7250: можно ли взять SC7280-драйверы

### 3.1 Что есть в mainline

- `drivers/clk/qcom/lpassaudiocc-sc7280.c`: compatible
  `qcom,sc7280-lpassaudiocc` (полный clock-контроллер) и
  `qcom,qcm6490-lpassaudiocc` (только reset-контроллер, `qcom_cc_probe_by_index(pdev, 1, ...)`).
  PLL: Zonda 1128.96 MHz (`l = 0x3a, alpha = 0xcccc`), запись 0x4=0x3b, 0x8=0xff05.
  Resets: `LPASS_AUDIO_SWR_RX_CGCR @0xa0 bit1`, `TX @0xa8`, `WSA @0xb0`.
  Clocks: CODEC_MEM* @0x1e000..., EXT_MCLK0/1 @0x20018/0x21018,
  RX_MCLK @0x240cc/0x240d4, AON TX_MCLK @0x1300c/0x13014 и т.д.
  Требует `power-domains` (GDSC `LPASS_AON_CC_LPASS_AUDIO_HM_GDSC`) и 2-й
  regmap-optimize (CSR @0x32a9000 в kodiak).
- `drivers/clk/qcom/lpasscorecc-sc7280.c`: compatible `qcom,sc7280-lpasscorecc`,
  `qcom,sc7280-lpasshm`; база 0x3900000; GDSC `LPASS_CORE_CC_LPASS_CORE_HM_GDSC`.
- `drivers/clk/qcom/lpasscc-sc7280.c`: compatible `qcom,sc7280-lpasscc`,
  reg-ы 0x3000000 (qdsp6ss) + 0x3c04000 (top_cc), требуется
  `clocks = <&gcc GCC_CFG_NOC_LPASS_CLK>`.

### 3.2 Сравнение со стоковым SM7250 (running.dts)

Стоковый SM7250 **не использует локальные LPASS CC**: LPASS-клоки приходят
через ADSP/q6core (`qcom,audio-ref-clk`, `qcom,codec-ext-clk-src`):
- `vote_lpass_core_hw`: `codec-ext-clk-src = <9>`;
- `vote_lpass_audio_hw`: `codec-ext-clk-src = <0xb>`;
- 8 «macro»-клоков: `qcom,codec-lpass-clk-id` 0x309..0x310 (нумерация стока
  своя; в mainline `q6dsp-lpass-ports.h`: WSA_CORE_MCLK=54, WSA_NPL=55,
  VA=56, TX=57/58, RX=59/60, VA_2X=61, vote: MACRO=102, DCODEC=103).
- частоты: TX/WSA/VA 0x124f800 = 19.2 MHz, RX 0x1588800 = 22.1184 MHz.
- макросы стока лежат по тем же адресам, что и SC7280-макросы mainline:
  `tx-macro@3220000`, `rx-macro@3200000`, `wsa-macro@3240000` (status disabled),
  `va-macro@3370000`; SoundWire: `swrm-io-base = <0x3230000>` (tx),
  `<0x3210000>` (rx).
- `qcom,fs-gen-sequence = <0x3000 1 0x3004 1 0x3080 2>` и
  `rx_mclk_mode_muxsel = <0x33240d8>`, `wsa_mclk_mode_muxsel = <0x33220d8>`,
  `va_mclk_mode_muxsel = <0x33a0000>`.

**Ключевое совпадение:** 0x33240d8 = 0x3300000 + 0x240d8 и 0x33220d8 =
0x3300000 + 0x220d8 — это в точности `mux_reg` GFM-клоков
`lpass-gfm-sm8250.c` (RX_MCLK_MCLK2 / WSA_MCLK), а 0x33a0000 = 0x3380000 +
0x20000 — `mux_reg` VA_MCLK из того же драйвера. Т.е. на SM7250 базы
LPASS_AUDIO_CC = 0x3300000 и LPASS_AON_CC = 0x3380000 и GFM-регистры
совпадают с mainline SM8250/SC7280.

### 3.3 Что мешает «просто взять sc7280-lpassaudiocc»

1. **Нет compatible-строки SM7250.** В of_match_table только
   `qcom,sc7280-lpassaudiocc` и `qcom,qcm6490-lpassaudiocc`. Формально DT с
   `compatible = "qcom,sc7280-lpassaudiocc"` на SM7250 привяжется (SoC-ID
   драйвер не проверяет), но это hardware-specific specialization, без гарантии.
2. **Нет локального GDSC/clock-consumer-окружения в sm7250.dtsi.** В sm7250.dtsi
   нет узлов 0x3300000/0x3380000/0x3900000, нет `LPASS_AUDIO_HM_GDSC` /
   `LPASS_CORE_HM_GDSC`, нет `#power-domain-cells`, нет
   `GCC_CFG_NOC_LPASS_CLK` в `include/dt-bindings/clock/qcom,sm7250-gcc.h`
   (есть только в `gcc-sc7280.h`). Значит `lpasscc-sc7280` и `lpasscorecc-sc7280`
   на SM7250 завести нельзя без портировки (нужны свои register offset’ы,
   PLL-конфиг, power-domains).
3. **PLL programming conflict.** Сток использует ADSP-голосование и GFM, а не
   локальный Zonda/Lucid PLL. Драйвер sc7280 при probe пишет PLL-конфиг в TT:
   можно сломать уже работающий ADSP-путь.
4. **SC7280 в kodiak.dtsi помечает эти CC как `status = "reserved"; /* Owned by
   ADSP firmware */`** — даже на самом SC7280 mainline-ядро эти контроллеры не
   владеет, а макросы берут `mclk/npl` из Clock Bypass/GFM + q6afe vote.
5. `sm7250.dtsi` не описывает SoundWire-контроллеры и макросы вообще (grep
   `qcom,soundwire|lpass-*-macro|lpassaudiocc|lpasscorecc` → пусто), тогда как
   `kodiak.dtsi` содержит полный набор: swr0@3210000, swr1@3230000,
   swr2@3250000, rx/tx/va/wsa macros, lpass_audiocc@3300000, lpass_aon@3380000,
   lpass_core@3900000, lpass_cpu@3987000, плюс `q6afecc` votes в va/wsa.

**Ответ:** использовать sc7280-драйвер напрямую на SM7250 «по тем же адресам»
нельзя/бесполезно: нужна отдельная портировка (compat + DT + PLL/GDSC + GCC
clock). Но она **не нужна**, если идти ADSP-путём.

### 3.4 Рабочая альтернатива без LPASS-клоков (рекомендация)

`CONFIG_CLK_GFM_LPASS_SM8250=m` уже включён. `lpass-gfm-sm8250.c` регистрирует
GFM-муксы с родителями `LPASS_CLK_ID_TX_CORE_MCLK`, `_RX_CORE_MCLK`,
`_WSA_CORE_MCLK`, `_TX_CORE_NPL_MCLK`, `_VA_CORE_MCLK`, `_VA_CORE_2X_MCLK` —
все они уже экспортируются `q6afe-clocks.ko` в узле `q6afecc` под ADSP APR,
который в sm7250.dtsi уже есть и, по словам пользователя, работает.
Рекомендуемый DT-подход для другого агента:
- `clock-controller@3300000 { compatible = "qcom,sm8250-lpass-audiocc"; ... }`
  с `clocks` из `<&q6afecc LPASS_CLK_ID_* LPASS_CLK_ATTRIBUTE_COUPLE_NO>`;
- `clock-controller@3380000 { compatible = "qcom,sm8250-lpass-aoncc"; ... }`;
- макросы `qcom,sc7280-lpass-{rx,tx,va}-macro` по 0x3200000/0x3220000/0x3370000
  с `mclk`/`npl` от GFM, `fsgen` от `<&q6afecc LPASS_HW_MACRO_VOTE...>` и
  `<&q6afecc LPASS_HW_DCODEC_VOTE...>`, без `power-domains` (тогда
  `lpass_macro_pds_init()` возвращает NULL и GDSC не требуется);
- SoundWire v1.6.0 @0x3210000/0x3230000 (WSA @0x3250000 — опционально, в стоке
  `wsa-macro` disabled), slave-узлы `sdw20217010d00` с портами как в
  `qcom,wcd938x-sdw.yaml`;
- machine driver `qcom,sm8250-sndcard` (уже `CONFIG_SND_SOC_SM8250=m`) умеет
  `qcom_snd_sdw_startup()` и `qcom_snd_wcd_jack_setup()` — т.е. ушница + mic
  через WCD938x возможны.

## 4. Что уже есть и что отсутствует в DT до звуковой карты

Есть в `sm7250.dtsi`:
- `adsp: remoteproc@3000000` (`qcom,sm7250-adsp-pas`, glink-edge label "lpass");
- внутри `apr` (`qcom,apr-v2`, `apr_audio_svc`, `APR_DOMAIN_ADSP`):
  `q6core@3`, `q6afe@4` с `q6afedai` и `q6afecc` (`#clock-cells = <2>`),
  `q6asm@7` с `q6asmdai`, `q6adm@8` с `q6routing`;
- пустой `sound: sound {}`;
- в бордной `sm7250-kc-mizuki04.dts`: `&q6afedai/dai@16` (PRIMARY_MI2S_RX),
  `&q6asmdai/dai@0`, `&sound` compatible `qcom,sm8250-sndcard` с MM1 + MI2S
  links и `speaker_amp: audio-codec@34` (`nxp,tfa9874`);
- в `sm7250-kc-mizuki04-x01a.dtsi`: `&sound` и `&speaker_amp` выключены.

Отсутствует (необходимо для ушницы/микрофонов):
- SoundWire-контроллеры и slave-узел WCD938x;
- макросы RX/TX/VA(+WSA), LPASS GFM clock-узлы, LPASS CPU/DMA;
- DAI-link’ы SoundWire/CDC_DMA в `&sound` (сейчас только MI2S + MM1);
- активный `&sound` (status disabled).

Минимальный «ADSP-only» звук: с текущим `&sound` (MM1 + MI2S, без кодеков)
карта может зарегистрироваться, но физического выхода нет; для микрофонов/
ушницы всё равно нужны SoundWire + WCD938x. Вендорский `audio_kaudio.ko`
не подходит: это `kc,kaudio` под `4.19.157-perf`, подписанный модуль с
вермаджином 4.19 — на 7.3 он не загрузится. Аналогично остальные
`audio_*.ko` (q6/wcd938x/bolero/tfa98xx) — стоковые 4.19-модули; подсказки
из них использованы только для адресов/клоков/uitable.

## 5. TFA98xx / громкий динамик

В стоке: `tfa98xx@34 { compatible = "nxp,tfa98xx"; reg = <0x34>; }`
(irq gpio58, reset gpio65), в mainline такого compatible нет. Бордная DTS
уже использует `nxp,tfa9874`, драйвер `tfa9874.c` проверяет revision == 0x0c74
и «bypasses CoolFlux DSP». `CONFIG_SND_SOC_TFA9874` сейчас =n — включается
patch-ом. Если реальная микросхема окажется TFA9888 с другой revision, драйвер
вернёт `-ENODEV`; тогда speaker-.link надо убрать из DTS, не трогая WCD-путь.

## 6. Итог

- Конфиг почти готов; практическое изменение — `--module SND_SOC_TFA9874`.
- SoundWire/WCD938x/Q6APR/LPASS config-опции уже =m, дополнительных `--enable`
  не требуется.
- LPASS clock: не портировать `lpassaudiocc-sc7280` на SM7250; использовать
  ADSP/q6afe + GFM (`CONFIG_CLK_GFM_LPASS_SM8250`, уже =m) и макросы с теми же
  MMIO-адресами, что и в стоке.
- Главный блокер звука сейчас — DTS (`&sound`/`&speaker_amp` disabled, нет SWR
  и WCD938x), а не Kconfig.
