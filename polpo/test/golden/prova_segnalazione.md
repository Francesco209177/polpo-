### Prova sul vero

- Scheda: Cardputer Adv
- Firmware: 0.6.0 (abc1234)
- Avvio numero: 42, durata della prova: 190 s
- Esito: 8 va · 1 non va · 1 saltati · 1 non fatti

| Passo | Esito | Dati | Nota |
|---|---|---|---|
| Schermo | va |  |  |
| Tastiera | NON VA | tasti diversi = 55 | il tasto \| non risponde |
| Suono | va |  |  |
| Batteria | va | livello (%) = 82, in carica = no |  |
| microSD | va | presente = sì, totale (MB) = 7629, scrittura (ms) = 180, lettura (ms) = 95, scrittura (KB/s) = 177, lettura (KB/s) = 336, uguale = sì |  |
| Memoria | va | libera (KB) = 182, blocco più grande (KB) = 107 |  |
| Wi-Fi | va | reti = 6 |  |
| Bluetooth | saltato |  |  |
| Infrarossi | va | segnali = 83 |  |
| Porta Grove | va | indirizzi = 0x28 |  |
| Prova di durata | non fatto |  |  |

<details><summary>Rapporto completo (JSON)</summary>

```json
{
  "tipo": "polpo-prova",
  "versione": 1,
  "firmware": "0.6.0",
  "commit": "abc1234",
  "scheda": "Cardputer Adv",
  "avvio": 42,
  "durata_s": 190,
  "riassunto": {
    "va": 8,
    "non_va": 1,
    "saltati": 1,
    "da_fare": 1
  },
  "passi": [
    {
      "id": "schermo",
      "esito": "va",
      "automatico": false,
      "durata_ms": 5200,
      "dati": {}
    },
    {
      "id": "tastiera",
      "esito": "non_va",
      "automatico": false,
      "durata_ms": 61000,
      "dati": {
        "tasti_diversi": 55
      },
      "nota": "il tasto | non risponde"
    },
    {
      "id": "suono",
      "esito": "va",
      "automatico": false,
      "durata_ms": 3100,
      "dati": {}
    },
    {
      "id": "batteria",
      "esito": "va",
      "automatico": true,
      "durata_ms": 2,
      "dati": {
        "livello": 82,
        "in_carica": false
      }
    },
    {
      "id": "microsd",
      "esito": "va",
      "automatico": true,
      "durata_ms": 310,
      "dati": {
        "presente": true,
        "totale_mb": 7629,
        "scrittura_ms": 180,
        "lettura_ms": 95,
        "scrittura_kbs": 177,
        "lettura_kbs": 336,
        "uguale": true
      }
    },
    {
      "id": "memoria",
      "esito": "va",
      "automatico": true,
      "durata_ms": 1,
      "dati": {
        "libera_kb": 182,
        "blocco_max_kb": 107
      }
    },
    {
      "id": "wifi",
      "esito": "va",
      "automatico": true,
      "durata_ms": 2400,
      "dati": {
        "reti": 6
      }
    },
    {
      "id": "bluetooth",
      "esito": "saltato",
      "automatico": true,
      "durata_ms": 900,
      "dati": {}
    },
    {
      "id": "infrarossi",
      "esito": "va",
      "automatico": false,
      "durata_ms": 7000,
      "dati": {
        "segnali": 83
      }
    },
    {
      "id": "grove",
      "esito": "va",
      "automatico": true,
      "durata_ms": 40,
      "dati": {
        "indirizzi": [
          "0x28"
        ]
      }
    },
    {
      "id": "durata",
      "esito": "da_fare",
      "automatico": true,
      "durata_ms": 0,
      "dati": {}
    }
  ]
}
```

</details>
