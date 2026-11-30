// Sentinella Wi-Fi: la parte pura (allarmi spiegati, tabelle, «le mie reti», rapporto).
// Copia JavaScript di studio/polpo_studio/protocols/wids.py, con gli stessi risultati (casi di prova generati da
// site/tests/studio/casi/genera_wids.py). La Sentinella gira sul Polpo (wids.start / wids.stop / wids.state, eventi
// wids.alarm e wids.stats): il Polpo ascolta soltanto le trame di gestione, non trasmette niente e dei dispositivi
// delle persone non conosce nemmeno l'indirizzo: qui arrivano solo i BSSID dei router.

export const PERCORSO_MIE_RETI = "/polpo/wifi/mie_reti.json";
export const MAX_RETI = 8; // reti nel file delle «mie reti» (e in «mine» di wids.start)
export const MAX_BSSID = 4; // router (BSSID) per rete
export const MAX_SSID_BYTE = 32;
export const CANALI = 13; // la Sentinella ascolta i canali da 1 a 13
export const CANALI_LIBERI = Object.freeze([1, 6, 11]); // i tre canali a 2,4 GHz che non si sovrappongono
export const MAX_ALLARMI = 200; // quanti allarmi tiene Polpo Studio
export const MAX_AVVISI = 20;
export const MAX_ANNIDAMENTO = 32; // livelli di elenchi e oggetti nel file delle mie reti

export const TIPI = Object.freeze(["deauth", "twin", "impostor", "beacon_flood"]);

const NOME_TIPO = {
  deauth: "Disconnessioni forzate",
  twin: "Rete gemella",
  impostor: "Rete imitata",
  beacon_flood: "Reti finte",
};
const CONTA_TIPO = {
  deauth: ["attacco di disconnessione", "attacchi di disconnessione"],
  twin: ["rete gemella", "reti gemelle"],
  impostor: ["rete imitata", "reti imitate"],
  beacon_flood: ["valanga di reti finte", "valanghe di reti finte"],
};
const DESCRIZIONE = {
  deauth: (rete) => `Qualcuno sta buttando giù la rete ${rete}`,
  twin: (rete) => `Rete gemella di ${rete} con sicurezza più debole`,
  impostor: (rete) => `Qualcuno imita la tua rete ${rete}`,
  beacon_flood: () => "Centinaia di reti finte",
};
const CONSIGLIO = {
  deauth: "Un dispositivo vicino manda trame di disconnessione: chi è collegato alla rete continua a perdere il "
    + "collegamento. Se la rete è tua, sul router attiva WPA3 o la protezione delle trame di gestione (802.11w, PMF).",
  twin: "C'è una seconda rete con lo stesso nome ma meno protetta (per esempio aperta): può essere una trappola per "
    + "leggere ciò che passa o rubare le password. Non collegarti alla copia; se il telefono te la propone, "
    + "dimentica la rete e ricollegati controllando la protezione.",
  impostor: "Un router che non è nell'elenco delle tue reti trasmette il nome della tua rete. Se è un tuo ripetitore "
    + "nuovo, aggiungi il suo BSSID in «Le mie reti»; altrimenti qualcuno la sta imitando.",
  beacon_flood: "Qualcuno annuncia molte reti finte tutte insieme, per confondere i telefoni vicini. Di solito è solo un "
    + "disturbo: non collegarti a reti che non conosci.",
};
export const PROTEZIONI = Object.freeze({ open: "aperta", wep: "WEP", wpa: "WPA", wpa2: "WPA2", wpa3: "WPA3", unknown: "sconosciuta" });

export const COLONNE_ALLARMI = Object.freeze(["Quando", "Tipo", "Che cosa succede", "BSSID", "Canale", "Segnale", "Quanti"]);
export const COLONNE_RETI = Object.freeze(["Rete", "BSSID", "Canale", "Protezione", "Segnale", "Tua"]);
export const COLONNE_CANALI = Object.freeze(["Canale", "Reti", "Trame", "Occupazione"]);
export const INTESTAZIONE_CSV = Object.freeze(["tempo_s", "tempo", "tipo", "descrizione", "ssid", "bssid", "canale", "segnale_dbm", "quanti", "simulato"]);

export const NOTA_PRIVACY = "La Sentinella ascolta soltanto: il Polpo non trasmette niente. Dalle trame legge solo i BSSID dei router "
  + "(indirizzi pubblici) e i nomi delle reti, mai gli indirizzi dei dispositivi delle persone.";

const BSSID = /^[0-9A-Fa-f]{2}([:-]?)[0-9A-Fa-f]{2}(?:\1[0-9A-Fa-f]{2}){4}$/;
const CONTROLLO = /[\x00-\x1f\x7f-\x9f]/g;
const SURROGATO = /[\ud800-\udfff]/u; // solo quelli spaiati: una coppia valida è un carattere solo
const SPAZI = /^[ \t\r\n]+|[ \t\r\n]+$/g;
const BARRA = 20; // caratteri della barra di testo dell'occupazione

/** Il file delle «mie reti», o una rete da aggiungere, non va bene: il messaggio spiega perché. */
export class MieRetiNonValide extends Error {
  constructor(messaggio) {
    super(messaggio);
    this.name = "MieRetiNonValide";
    this.tipo = "MieRetiNonValide";
  }
}

/** Un valore per wids.start che il Polpo rifiuterebbe. */
export class ArgomentoNonValido extends Error {
  constructor(messaggio) {
    super(messaggio);
    this.name = "ArgomentoNonValido";
    this.tipo = "ArgomentoNonValido";
  }
}

// ---------------- piccoli strumenti ----------------

const oggetto = (v) => v !== null && typeof v === "object" && !Array.isArray(v);
const campo = (d, k) => (Object.prototype.hasOwnProperty.call(d, k) ? d[k] : undefined);
const togliSpazi = (s) => s.replace(SPAZI, "");
const utf8 = new TextEncoder();

/** Un numero intero nell'intervallo, altrimenti `predefinito` (i booleani non sono numeri). */
function intero(v, minimo, massimo, predefinito = 0) {
  if (typeof v !== "number" || !Number.isInteger(v) || v < minimo || v > massimo) return predefinito;
  return v + 0; // -0 diventa 0
}

const testo = (v) => (typeof v === "string" ? v : "");

/** Il testo con i caratteri di controllo sostituiti da «�»; con `massimo` al più quei caratteri, con «…». */
export function leggibile(t, massimo = 0) {
  let s = t.replace(CONTROLLO, "�");
  if (massimo) {
    const c = Array.from(s);
    if (c.length > massimo) s = c.slice(0, massimo).join("") + "…";
  }
  return s;
}

const plurale = (n, uno, tanti) => `${n} ${n === 1 ? uno : tanti}`;

// ---------------- BSSID e nomi di rete ----------------

/**
 * «aa-bb-cc-dd-ee-ff», «AABBCCDDEEFF»… → «AA:BB:CC:DD:EE:FF». null se non è il BSSID di un router (sei coppie di cifre
 * esadecimali, non tutto zero, non un indirizzo di gruppo come FF:FF:FF:FF:FF:FF).
 */
export function normalizzaBssid(t) {
  if (typeof t !== "string") return null;
  const s = togliSpazi(t);
  if (!BSSID.test(s)) return null;
  const cifre = s.replace(/[:-]/g, "").toUpperCase();
  if (parseInt(cifre.slice(0, 2), 16) & 1 || cifre === "000000000000") return null;
  return cifre.match(/../g).join(":");
}

/** Perché il nome non può essere quello di una tua rete (null se va bene). */
export function erroreSsid(ssid) {
  if (typeof ssid !== "string" || ssid === "") return "manca il nome della rete";
  if (SURROGATO.test(ssid)) return "il nome contiene caratteri rovinati";
  if (utf8.encode(ssid).length > MAX_SSID_BYTE) return `il nome è più lungo di ${MAX_SSID_BYTE} byte`;
  return null;
}

/** «Casa», oppure «senza nome (AA:BB:…)» per una rete nascosta. */
export function nomeRete(ssid, bssid = "") {
  const s = testo(ssid);
  if (s) return `«${leggibile(s, 40)}»`;
  const b = testo(bssid);
  return b ? `senza nome (${leggibile(b, 20)})` : "senza nome";
}

/** Il nome da mostrare in una tabella: «(nascosta)» se manca. */
export function ssidVisibile(ssid) {
  const s = testo(ssid);
  return s ? leggibile(s, 40) : "(nascosta)";
}

export function protezione(auth) {
  return typeof auth === "string" && Object.hasOwn(PROTEZIONI, auth) ? PROTEZIONI[auth] : PROTEZIONI.unknown;
}

// ---------------- allarmi ----------------

/** Un allarme ricevuto (evento wids.alarm o voce di «alarms»), con i campi controllati. */
export function allarme(d, simulato = false) {
  const o = oggetto(d) ? d : {};
  return {
    type: testo(campo(o, "type")),
    ssid: testo(campo(o, "ssid")),
    bssid: normalizzaBssid(campo(o, "bssid")) || "",
    channel: intero(campo(o, "channel"), 0, 14),
    count: intero(campo(o, "count"), 0, 0xffffffff),
    rssi: intero(campo(o, "rssi"), -127, 20),
    t_s: intero(campo(o, "t_s"), 0, 0xffffffff),
    simulated: !!simulato || campo(o, "simulated") === true,
  };
}

export function nomeTipo(tipo) {
  if (Object.hasOwn(NOME_TIPO, tipo)) return NOME_TIPO[tipo];
  return "Altro: " + (leggibile(tipo, 24) || "?");
}

/** La frase dell'allarme, es. «Qualcuno sta buttando giù la rete «Casa»». */
export function descrizione(a) {
  const rete = nomeRete(a.ssid, a.bssid);
  if (Object.hasOwn(DESCRIZIONE, a.type)) return DESCRIZIONE[a.type](rete);
  return `Allarme sconosciuto «${leggibile(a.type, 24)}» sulla rete ${rete}`;
}

/** Che cosa fare quando scatta un allarme di questo tipo. */
export function consiglio(tipo) {
  return Object.hasOwn(CONSIGLIO, tipo) ? CONSIGLIO[tipo] : "Un allarme che questa versione di Polpo Studio non conosce: aggiorna Polpo Studio.";
}

/** Secondi dall'accensione della Sentinella → «0:42», «12:05», «1:02:03». */
export function tempo(tS) {
  const t = Math.max(0, Math.trunc(tS));
  const h = Math.floor(t / 3600), m = Math.floor((t % 3600) / 60), s = t % 60;
  const due = (x) => String(x).padStart(2, "0");
  return h ? `${h}:${due(m)}:${due(s)}` : `${m}:${due(s)}`;
}

/** Quante trame (o reti nuove) hanno fatto scattare l'allarme. */
export function conteggio(a) {
  const n = a.count ?? 0;
  if (a.type === "deauth") return plurale(n, "trama di disconnessione", "trame di disconnessione");
  if (a.type === "beacon_flood") return plurale(n, "rete nuova", "reti nuove");
  return plurale(n, "trama", "trame");
}

export const segnale = (rssi) => (rssi ? `${rssi} dBm` : "—");
export const canale = (c) => (c ? String(c) : "—");

/** Le celle di una riga della tabella degli allarmi (vedi COLONNE_ALLARMI). */
export function rigaAllarme(a) {
  return [tempo(a.t_s), nomeTipo(a.type), descrizione(a), a.bssid || "—", canale(a.channel), segnale(a.rssi), conteggio(a)];
}

/** Una riga per il registro e gli avvisi. */
export function testoAllarme(a) {
  const parti = [`[${tempo(a.t_s)}] ${descrizione(a)}`];
  if (a.channel) parti.push(`canale ${a.channel}`);
  parti.push(conteggio(a));
  if (a.rssi) parti.push(segnale(a.rssi));
  if (a.simulated) parti.push("SIMULATO");
  return parti.join(" · ");
}

/** Lo stesso allarme arriva come evento e nelle risposte di wids.state: questo lo riconosce. */
export function chiaveAllarme(a) {
  return [a.type, a.ssid, a.bssid, a.t_s, a.count];
}

/** Gli allarmi già visti più quelli nuovi, senza doppioni; al più gli ultimi `massimo`. */
export function unisciAllarmi(vecchi, nuovi, massimo = MAX_ALLARMI) {
  const out = [...vecchi];
  const viste = new Set(out.map((a) => JSON.stringify(chiaveAllarme(a))));
  for (const a of nuovi) {
    const k = JSON.stringify(chiaveAllarme(a));
    if (!viste.has(k)) {
      viste.add(k);
      out.push(a);
    }
  }
  return massimo > 0 ? out.slice(-massimo) : [];
}

/** «Nessun allarme.» oppure «3 allarmi: 2 attacchi di disconnessione, 1 rete gemella.» */
export function riassuntoAllarmi(allarmi) {
  if (!allarmi.length) return "Nessun allarme.";
  const conta = new Map();
  for (const a of allarmi) {
    const k = Object.hasOwn(CONTA_TIPO, a.type) ? a.type : "?";
    conta.set(k, (conta.get(k) || 0) + 1);
  }
  const parti = TIPI.filter((t) => conta.has(t)).map((t) => plurale(conta.get(t), ...CONTA_TIPO[t]));
  if (conta.has("?")) parti.push(plurale(conta.get("?"), "altro", "altri"));
  return `${plurale(allarmi.length, "allarme", "allarmi")}: ${parti.join(", ")}.`;
}

// ---------------- statistiche e stato ----------------

/** L'evento wids.stats, controllato. */
export function statistiche(d) {
  const o = oggetto(d) ? d : {};
  return {
    frames: intero(campo(o, "frames"), 0, 0xffffffff),
    networks: intero(campo(o, "networks"), 0, 0xffff),
    channel: intero(campo(o, "channel"), 0, CANALI),
  };
}

/** «1234 trame di gestione · 7 reti · canale 6 (li ascolta tutti, da 1 a 13)». */
export function testoStatistiche(s, scelto = 0) {
  const ch = `canale ${canale(s.channel)}` + (scelto === 0 ? " (li ascolta tutti, da 1 a 13)" : "");
  return [plurale(s.frames, "trama di gestione", "trame di gestione"), plurale(s.networks, "rete", "reti"), ch].join(" · ");
}

function rete(d) {
  const o = oggetto(d) ? d : {};
  const auth = campo(o, "auth");
  return {
    ssid: testo(campo(o, "ssid")),
    bssid: normalizzaBssid(campo(o, "bssid")) || "",
    channel: intero(campo(o, "channel"), 0, 14),
    auth: typeof auth === "string" && Object.hasOwn(PROTEZIONI, auth) ? auth : "unknown",
    rssi: intero(campo(o, "rssi"), -127, 20),
    mine: campo(o, "mine") === true,
  };
}

/** Sempre 13 voci, dal canale 1 al 13 (quelle mancanti o rovinate valgono zero). */
export function canali(lista) {
  const per = new Map();
  for (const x of Array.isArray(lista) ? lista : []) {
    if (!oggetto(x)) continue;
    const c = intero(campo(x, "channel"), 1, CANALI);
    if (c && !per.has(c)) {
      per.set(c, { channel: c, networks: intero(campo(x, "networks"), 0, 0xffff), frames: intero(campo(x, "frames"), 0, 0xffffffff) });
    }
  }
  return Array.from({ length: CANALI }, (_, i) => per.get(i + 1) || { channel: i + 1, networks: 0, frames: 0 });
}

/** La risposta di wids.state, controllata. */
export function stato(d, simulato = false) {
  const o = oggetto(d) ? d : {};
  const reti = campo(o, "networks"), allarmi = campo(o, "alarms");
  return {
    active: campo(o, "active") === true,
    channel: intero(campo(o, "channel"), 0, CANALI),
    frames: intero(campo(o, "frames"), 0, 0xffffffff),
    networks: Array.isArray(reti) ? reti.slice(0, 40).map(rete) : [],
    channels: canali(campo(o, "channels")),
    alarms: Array.isArray(allarmi) ? allarmi.slice(-20).map((x) => allarme(x, simulato)) : [],
  };
}

/** Le reti viste, le tue per prime e poi dalla più forte (a parità, nell'ordine in cui sono arrivate). */
export function ordinaReti(reti) {
  const chiave = (i) => [reti[i].mine ? 0 : 1, reti[i].rssi ? -reti[i].rssi : 999, i];
  const indici = reti.map((_, i) => i);
  indici.sort((x, y) => {
    const a = chiave(x), b = chiave(y);
    for (let k = 0; k < a.length; k++) if (a[k] !== b[k]) return a[k] - b[k];
    return 0;
  });
  return indici.map((i) => reti[i]);
}

/** Le righe della tabella delle reti, nell'ordine di ordinaReti (vedi COLONNE_RETI). */
export function righeReti(reti) {
  return ordinaReti(reti).map((r) => [ssidVisibile(r.ssid), r.bssid || "—", canale(r.channel), protezione(r.auth), segnale(r.rssi), r.mine ? "sì" : ""]);
}

/** Per il grafico: ogni canale con la sua parte (0…1) rispetto al canale con più trame. */
export function barreCanali(lista) {
  const massimo = lista.reduce((m, c) => Math.max(m, c.frames), 0);
  return lista.map((c) => ({ canale: c.channel, reti: c.networks, trame: c.frames, frazione: massimo ? c.frames / massimo : 0 }));
}

export function barraTesto(frazione) {
  const n = Math.floor(frazione * BARRA + 0.5);
  return n ? "█".repeat(n) : frazione > 0 ? "▏" : "";
}

/** La tabella dei canali (vedi COLONNE_CANALI); il canale che il Polpo sta ascoltando è segnato. */
export function righeCanali(lista, attuale = 0) {
  return barreCanali(lista).map((b) => [String(b.canale) + (b.canale === attuale ? " ◀" : ""), String(b.reti), String(b.trame), barraTesto(b.frazione)]);
}

/** Tra 1, 6 e 11 il più libero (meno reti, poi meno trame); null se non si è ancora sentito niente. */
export function canaleConsigliato(lista) {
  if (!lista.some((c) => c.frames || c.networks)) return null;
  const per = new Map(lista.map((c) => [c.channel, c]));
  let migliore = null, chiave = null;
  for (const c of CANALI_LIBERI) {
    const x = per.get(c) || { networks: 0, frames: 0 };
    const k = [x.networks, x.frames, c];
    if (!chiave || k[0] < chiave[0] || (k[0] === chiave[0] && (k[1] < chiave[1] || (k[1] === chiave[1] && k[2] < chiave[2])))) {
      migliore = c;
      chiave = k;
    }
  }
  return migliore;
}

export function testoCanaleConsigliato(c) {
  if (c === null || c === undefined) return "Ascolta qualche secondo su tutti i canali per sapere qual è il più libero.";
  return `Per la tua rete il canale più libero è il ${c} (tra 1, 6 e 11, i tre che non si sovrappongono).`;
}

// ---------------- «le mie reti» ----------------

/**
 * Controlla e mette in ordine le «mie reti»: BSSID scritti tutti allo stesso modo, senza doppioni, reti con lo stesso
 * nome unite, al più 8 reti e 4 BSSID per rete. Ciò che non va è tolto, con un avviso che lo spiega.
 * @returns {{reti: {ssid: string, bssids: string[]}[], avvisi: string[]}}
 */
export function normalizzaMieReti(voci) {
  if (!Array.isArray(voci)) throw new MieRetiNonValide('Le mie reti devono essere un elenco: [{"ssid": "…", "bssids": ["AA:BB:CC:DD:EE:FF"]}].');
  let avvisi = [];
  const ordine = [];
  const bssidDi = new Map();
  voci.forEach((v, i0) => {
    const i = i0 + 1;
    if (!oggetto(v)) {
      avvisi.push(`Voce ${i}: non è una rete, tolta.`);
      return;
    }
    const ssid = campo(v, "ssid");
    const err = erroreSsid(ssid);
    if (err !== null) {
      const nome = typeof ssid === "string" && ssid ? ` (${nomeRete(ssid)})` : "";
      avvisi.push(`Voce ${i}${nome}: ${err}, tolta.`);
      return;
    }
    const nome = nomeRete(ssid);
    if (bssidDi.has(ssid)) avvisi.push(`${nome} compare più volte: i suoi BSSID sono stati uniti.`);
    else {
      ordine.push(ssid);
      bssidDi.set(ssid, []);
    }
    let grezzi = campo(v, "bssids");
    if (!Array.isArray(grezzi)) grezzi = [];
    for (const b of grezzi) {
      const n = normalizzaBssid(b);
      if (n === null) {
        if (typeof b === "string") avvisi.push(`${nome}: «${leggibile(b, 40)}» non è il BSSID di un router (es. AA:BB:CC:DD:EE:FF), tolto.`);
        else avvisi.push(`${nome}: un BSSID non è un testo, tolto.`);
      } else if (!bssidDi.get(ssid).includes(n)) bssidDi.get(ssid).push(n);
    }
  });
  let reti = [];
  for (const ssid of ordine) {
    const nome = nomeRete(ssid);
    let bs = bssidDi.get(ssid);
    if (!bs.length) {
      avvisi.push(`${nome}: nessun BSSID valido, rete tolta (servono i BSSID dei tuoi router).`);
      continue;
    }
    if (bs.length > MAX_BSSID) {
      avvisi.push(`${nome}: al massimo ${MAX_BSSID} BSSID per rete, tolti gli altri (${bs.length - MAX_BSSID}).`);
      bs = bs.slice(0, MAX_BSSID);
    }
    reti.push({ ssid, bssids: bs });
  }
  if (reti.length > MAX_RETI) {
    avvisi.push(`Al massimo ${MAX_RETI} reti: tolte le ultime (${reti.length - MAX_RETI}).`);
    reti = reti.slice(0, MAX_RETI);
  }
  if (avvisi.length > MAX_AVVISI) avvisi = [...avvisi.slice(0, MAX_AVVISI - 1), `…e altri ${avvisi.length - MAX_AVVISI + 1} problemi.`];
  return { reti, avvisi };
}

/** Quanti elenchi e oggetti uno dentro l'altro, al massimo (fuori dai testi). */
function annidamento(t) {
  let massimo = 0, livello = 0, inTesto = false, escape = false;
  for (const c of t) {
    if (inTesto) {
      if (escape) escape = false;
      else if (c === "\\") escape = true;
      else if (c === '"') inTesto = false;
    } else if (c === '"') inTesto = true;
    else if (c === "[" || c === "{") massimo = Math.max(massimo, ++livello);
    else if (c === "]" || c === "}") livello--;
  }
  return massimo;
}

/**
 * Il file mie_reti.json letto dal Polpo (Uint8Array o testo): {reti, avvisi} come normalizzaMieReti.
 * Un file vuoto è un elenco vuoto; un file rovinato lancia MieRetiNonValide.
 */
export function leggiMieReti(dati) {
  let t = dati;
  if (dati instanceof Uint8Array) {
    try {
      t = new TextDecoder("utf-8", { fatal: true, ignoreBOM: true }).decode(dati);
    } catch {
      throw new MieRetiNonValide("Il file delle mie reti non è un testo UTF-8.");
    }
  }
  if (t.startsWith("﻿")) t = t.slice(1);
  if (togliSpazi(t) === "") return { reti: [], avvisi: [] };
  let voci;
  try {
    if (annidamento(t) > MAX_ANNIDAMENTO) throw new Error("troppi livelli");
    voci = JSON.parse(t);
  } catch {
    throw new MieRetiNonValide("Il file delle mie reti non è un JSON valido.");
  }
  return normalizzaMieReti(voci);
}

/**
 * Il testo del file mie_reti.json (le reti vanno prima messe in ordine con normalizzaMieReti): come lo scrive il Polpo,
 * una rete per riga, facile da leggere e da correggere a mano.
 */
export function scriviMieReti(reti) {
  if (!reti.length) return "[]\n";
  const righe = reti.map((r) => `  {"ssid": ${JSON.stringify(r.ssid)}, "bssids": [${r.bssids.map((b) => JSON.stringify(b)).join(", ")}]}`);
  return "[\n" + righe.join(",\n") + "\n]\n";
}

const copia = (reti) => reti.map((r) => ({ ssid: r.ssid, bssids: [...r.bssids] }));

/**
 * Le reti con in più il router `bssid` della rete `ssid` (anche una rete nuova). Lancia MieRetiNonValide se il nome
 * o il BSSID non vanno bene, o se si superano i limiti.
 */
export function aggiungiRete(reti, ssid, bssid) {
  const err = erroreSsid(ssid);
  if (err !== null) throw new MieRetiNonValide(err[0].toUpperCase() + err.slice(1) + ".");
  const b = normalizzaBssid(bssid);
  if (b === null) throw new MieRetiNonValide(`«${typeof bssid === "string" ? leggibile(bssid, 40) : "?"}» non è il BSSID di un router (es. AA:BB:CC:DD:EE:FF).`);
  const out = copia(reti);
  for (const r of out) {
    if (r.ssid === ssid) {
      if (r.bssids.includes(b)) return out;
      if (r.bssids.length >= MAX_BSSID) throw new MieRetiNonValide(`${nomeRete(ssid)} ha già ${MAX_BSSID} BSSID: è il massimo.`);
      r.bssids.push(b);
      return out;
    }
  }
  if (out.length >= MAX_RETI) throw new MieRetiNonValide(`Ci sono già ${MAX_RETI} reti: è il massimo.`);
  out.push({ ssid, bssids: [b] });
  return out;
}

/** Le reti senza quel router; una rete senza più router sparisce. */
export function togliBssid(reti, ssid, bssid) {
  const out = [];
  for (const r of copia(reti)) {
    if (r.ssid === ssid) {
      r.bssids = r.bssids.filter((b) => b !== bssid);
      if (!r.bssids.length) continue;
    }
    out.push(r);
  }
  return out;
}

export function togliRete(reti, ssid) {
  return copia(reti).filter((r) => r.ssid !== ssid);
}

/** ««Casa» (2 router), «Laboratorio» (1 router)» oppure «nessuna». */
export function testoMieReti(reti) {
  if (!reti.length) return "nessuna";
  return reti.map((r) => `${nomeRete(r.ssid)} (${plurale(r.bssids.length, "router", "router")})`).join(", ");
}

/**
 * Gli argomenti di wids.start: il canale (0 = tutti, oppure 1–13) e, se le hai, le tue reti.
 * `reti` null = il Polpo usa il suo file delle mie reti.
 */
export function argomentiAvvio(canaleScelto, reti = null) {
  const c = intero(canaleScelto, 0, CANALI, -1);
  if (c < 0) throw new ArgomentoNonValido("Canale non valido: 0 per ascoltarli tutti, oppure da 1 a 13.");
  const args = { channel: c };
  if (reti !== null && reti !== undefined) args.mine = normalizzaMieReti(reti).reti;
  return args;
}

// ---------------- rapporto ----------------

function cellaCsv(v) {
  if (["=", "+", "-", "@", "\t", "\r"].includes(v.slice(0, 1))) v = "'" + v; // un foglio di calcolo non deve scambiare un nome di rete per una formula
  if (/[,"\r\n]/.test(v) || v !== v.replace(/^ +| +$/g, "")) v = '"' + v.replaceAll('"', '""') + '"';
  return v;
}

/** Gli allarmi in CSV (separati da virgole, UTF-8), una riga per allarme. */
export function csvAllarmi(allarmi) {
  const righe = [INTESTAZIONE_CSV.join(",")];
  for (const a of allarmi) {
    righe.push([
      String(a.t_s), tempo(a.t_s), cellaCsv(a.type), cellaCsv(descrizione(a)), cellaCsv(a.ssid), a.bssid,
      String(a.channel), a.rssi ? String(a.rssi) : "", String(a.count), a.simulated ? "sì" : "no",
    ].join(","));
  }
  return righe.join("\n") + "\n";
}

/** Il rapporto in testo semplice: riassunto, un paragrafo per allarme, che cosa fare, le tue reti, privacy. */
export function testoRapporto(allarmi, { creato, firmware = "", mieReti = null } = {}) {
  const righe = ["Sentinella Wi-Fi — rapporto degli allarmi", `Creato il ${creato}` + (firmware ? ` · Polpo: firmware ${leggibile(firmware, 40)}` : "")];
  if (allarmi.some((a) => a.simulated)) righe.push("ATTENZIONE: contiene allarmi SIMULATI (dal Polpo virtuale): non sono attacchi veri.");
  righe.push("", riassuntoAllarmi(allarmi));
  allarmi.forEach((a, i) => {
    const dettagli = [`canale ${canale(a.channel)}`, `segnale ${segnale(a.rssi)}`, conteggio(a), `BSSID ${a.bssid || "—"}`];
    if (a.simulated) dettagli.push("SIMULATO");
    righe.push("", `${i + 1}. [${tempo(a.t_s)} dall'accensione] ${descrizione(a)}`, "   " + dettagli.join(" · "));
  });
  const tipi = TIPI.filter((t) => allarmi.some((a) => a.type === t));
  if (tipi.length) {
    righe.push("", "Che cosa fare");
    for (const t of tipi) righe.push(`- ${nomeTipo(t)}: ${consiglio(t)}`);
  }
  if (mieReti !== null && mieReti !== undefined) righe.push("", `Le mie reti: ${testoMieReti(mieReti)}.`);
  righe.push("", NOTA_PRIVACY);
  return righe.join("\n") + "\n";
}

/** `quando` come «20261130-0942». */
export function nomeFileRapporto(quando, estensione = "txt") {
  return `sentinella-wifi-${quando}.${estensione}`;
}
