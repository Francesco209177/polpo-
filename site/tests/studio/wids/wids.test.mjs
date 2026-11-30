// Parità della Sentinella Wi-Fi (protocolli/wids.js) con studio/polpo_studio/protocols/wids.py, sui casi generati da
// site/tests/studio/casi/genera_wids.py: allarmi, statistiche, stati, «le mie reti», argomenti di wids.start, rapporti.
// Convenzioni dei casi (come nfc_vari): byte in esadecimale, errori {tipo, msg}, {cp: [...]} per i surrogati isolati.
import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import * as W from "../../../assets/js/studio/protocolli/wids.js";
import { B, confronta } from "../nfc_vari/aiuto.mjs";

const C = JSON.parse(readFileSync(new URL("../casi/wids/wids.json", import.meta.url), "utf8"));

/** Ingressi dei casi → valori JavaScript: {cp: [...]} diventa un testo, anche dentro elenchi e oggetti. */
function D(x) {
  if (Array.isArray(x)) return x.map(D);
  if (x && typeof x === "object") {
    if ("cp" in x && Object.keys(x).length === 1) return String.fromCodePoint(...x.cp);
    return Object.fromEntries(Object.entries(x).map(([k, v]) => [k, D(v)]));
  }
  return x;
}

const SURROGATO = /[\ud800-\udfff]/u;
/** Risultati JavaScript → forma dei casi: i testi con surrogati isolati come {cp: [...]}. */
function J(x) {
  if (typeof x === "string") return SURROGATO.test(x) ? { cp: Array.from(x, (c) => c.codePointAt(0)) } : x;
  if (Array.isArray(x)) return x.map(J);
  if (x && typeof x === "object") return Object.fromEntries(Object.entries(x).map(([k, v]) => [k, J(v)]));
  return x;
}

/** Come esito() del generatore: {ok} oppure {errore: {tipo, msg}}; gli errori senza `tipo` sono difetti. */
function esito(f) {
  let r;
  try {
    r = f();
  } catch (e) {
    if (!e.tipo) throw e;
    return { errore: { tipo: e.tipo, msg: e.message } };
  }
  return { ok: J(r) };
}

test("wids: costanti uguali a Polpo Studio per PC", () => {
  const K = C.costanti;
  assert.equal(W.PERCORSO_MIE_RETI, K.percorso);
  assert.deepStrictEqual([W.MAX_RETI, W.MAX_BSSID, W.MAX_SSID_BYTE, W.CANALI, W.MAX_ALLARMI, W.MAX_AVVISI, W.MAX_ANNIDAMENTO],
    [K.max_reti, K.max_bssid, K.max_ssid_byte, K.canali, K.max_allarmi, K.max_avvisi, K.max_annidamento]);
  assert.deepStrictEqual([...W.CANALI_LIBERI], K.canali_liberi);
  assert.deepStrictEqual([...W.TIPI], K.tipi);
  assert.deepStrictEqual({ ...W.PROTEZIONI }, K.protezioni);
  assert.deepStrictEqual([...W.COLONNE_ALLARMI], K.colonne_allarmi);
  assert.deepStrictEqual([...W.COLONNE_RETI], K.colonne_reti);
  assert.deepStrictEqual([...W.COLONNE_CANALI], K.colonne_canali);
  assert.deepStrictEqual([...W.INTESTAZIONE_CSV], K.intestazione_csv);
  assert.equal(W.NOTA_PRIVACY, K.nota_privacy);
});

test("wids: BSSID, nomi di rete, protezioni, tempi", () => {
  confronta(C.bssid, (c) => W.normalizzaBssid(D(c.in)));
  confronta(C.ssid, (c) => W.erroreSsid(D(c.in)));
  confronta(C.nomi, (c) => J({ rete: W.nomeRete(D(c.ssid), D(c.bssid)), visibile: W.ssidVisibile(D(c.ssid)) }), (c) => ({ rete: c.rete, visibile: c.visibile }));
  confronta(C.leggibile, (c) => J(W.leggibile(D(c.t), c.m)));
  confronta(C.protezione, (c) => W.protezione(D(c.in)));
  confronta(C.tempo, (c) => W.tempo(c.t));
});

test("wids: allarmi spiegati (righe, testi, consigli)", () => {
  const n = confronta(C.allarmi, (c) => {
    const a = W.allarme(D(c.d), c.sim);
    return J({
      a, riga: W.rigaAllarme(a), testo: W.testoAllarme(a), descrizione: W.descrizione(a), nome_tipo: W.nomeTipo(a.type),
      consiglio: W.consiglio(a.type), conteggio: W.conteggio(a), chiave: W.chiaveAllarme(a),
    });
  }, (c) => ({ a: c.a, riga: c.riga, testo: c.testo, descrizione: c.descrizione, nome_tipo: c.nome_tipo, consiglio: c.consiglio, conteggio: c.conteggio, chiave: c.chiave }));
  assert.ok(n > 200, `solo ${n} casi`);
  confronta(C.unisci, (c) => J(W.unisciAllarmi(D(c.vecchi).map((x) => W.allarme(x)), D(c.nuovi).map((x) => W.allarme(x)), c.massimo)));
  confronta(C.riassunti, (c) => W.riassuntoAllarmi(D(c.allarmi).map((x) => W.allarme(x))));
});

test("wids: statistiche, stato, reti e canali", () => {
  confronta(C.statistiche, (c) => {
    const s = W.statistiche(D(c.d));
    return { s, testo: W.testoStatistiche(s, c.scelto) };
  }, (c) => ({ s: c.s, testo: c.testo }));
  confronta(C.stati, (c) => {
    const st = W.stato(D(c.d), c.sim);
    const consigliato = W.canaleConsigliato(st.channels);
    return J({
      r: st, righe_reti: W.righeReti(st.networks), ordine: W.ordinaReti(st.networks).map((r) => r.bssid),
      righe_canali: W.righeCanali(st.channels, st.channel), barre: W.barreCanali(st.channels), consigliato,
      testo_consigliato: W.testoCanaleConsigliato(consigliato),
    });
  }, (c) => ({ r: c.r, righe_reti: c.righe_reti, ordine: c.ordine, righe_canali: c.righe_canali, barre: c.barre, consigliato: c.consigliato, testo_consigliato: c.testo_consigliato }));
  confronta(C.barre_testo, (c) => W.barraTesto(c.f));
});

test("wids: file delle mie reti letto, controllato e riscritto", () => {
  const n = confronta(C.letture, (c) => {
    const r = esito(() => W.leggiMieReti(B(c.dati)));
    if (!("ok" in r)) return { r };
    return { r, scritto: J(W.scriviMieReti(W.leggiMieReti(B(c.dati)).reti)) };
  }, (c) => ("scritto" in c ? { r: c.r, scritto: c.scritto } : { r: c.r }));
  assert.ok(n > 300);
  assert.ok(C.letture.filter((c) => "ok" in c.r).length > 100 && C.letture.filter((c) => "errore" in c.r).length > 100);
  // anche dal testo, non solo dai byte
  assert.deepStrictEqual(W.leggiMieReti('﻿[{"ssid": "Casa", "bssids": ["02-00-00-00-10-01"]}]'), { reti: [{ ssid: "Casa", bssids: ["02:00:00:00:10:01"] }], avvisi: [] });
  confronta(C.normalizza, (c) => esito(() => W.normalizzaMieReti(D(c.voci))));
});

test("wids: aggiungere e togliere reti, argomenti di wids.start", () => {
  confronta(C.aggiungi, (c) => esito(() => W.aggiungiRete(D(c.reti), D(c.ssid), D(c.bssid))));
  confronta(C.togli, (c) => J({ bssid_r: W.togliBssid(D(c.reti), D(c.ssid), c.bssid), rete_r: W.togliRete(D(c.reti), D(c.ssid)), testo: W.testoMieReti(D(c.reti)) }),
    (c) => ({ bssid_r: c.bssid_r, rete_r: c.rete_r, testo: c.testo }));
  confronta(C.avvio, (c) => esito(() => W.argomentiAvvio(D(c.canale), D(c.reti))));
  // le reti di partenza non cambiano
  const reti = [{ ssid: "Casa", bssids: ["02:00:00:00:10:01"] }];
  W.aggiungiRete(reti, "Casa", "02:00:00:00:10:02");
  W.togliBssid(reti, "Casa", "02:00:00:00:10:01");
  assert.deepStrictEqual(reti, [{ ssid: "Casa", bssids: ["02:00:00:00:10:01"] }]);
});

test("wids: rapporto in testo e CSV", () => {
  confronta(C.csv, (c) => J(W.csvAllarmi(D(c.allarmi).map((x) => W.allarme(x, c.sim)))));
  confronta(C.rapporti, (c) => J(W.testoRapporto(D(c.allarmi).map((x) => W.allarme(x, c.sim)), { creato: c.creato, firmware: D(c.firmware), mieReti: D(c.mie_reti) })));
  confronta(C.nomi_file, (c) => W.nomeFileRapporto(c.quando, c.est));
});
