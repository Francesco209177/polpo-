// Parità della Rete del Polpo (protocolli/rete.js) con studio/polpo_studio/protocols/rete.py, sui casi generati da
// site/tests/studio/casi/genera_rete.py: controlli prima dell'invio (nome della rete, password, indirizzi, nomi),
// risposte di net.saved / net.info / net.discover / net.ports / net.ping / net.dns / ui.profile, errori spiegati, rapporti.
// Convenzioni dei casi (come wids): errori {tipo, msg}, {cp: [...]} per i surrogati isolati.
import test from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import * as R from "../../../assets/js/studio/protocolli/rete.js";
import { confronta } from "../nfc_vari/aiuto.mjs";

const C = JSON.parse(readFileSync(new URL("../casi/rete/rete.json", import.meta.url), "utf8"));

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

test("rete: costanti uguali a Polpo Studio per PC", () => {
  const K = C.costanti;
  assert.deepStrictEqual(
    [R.MAX_SSID_BYTE, R.MIN_PASSWORD, R.MAX_PASSWORD, R.MAX_RETI, R.MAX_DISPOSITIVI, R.MAX_SERVIZI, R.MAX_DNS, R.MAX_INDIRIZZI, R.MIN_PING, R.MAX_PING, R.PING_PREDEFINITO, R.MAX_MS, R.MAX_HOST],
    [K.max_ssid_byte, K.min_password, K.max_password, K.max_reti, K.max_dispositivi, K.max_servizi, K.max_dns, K.max_indirizzi, K.min_ping, K.max_ping, K.ping_predefinito, K.max_ms, K.max_host]);
  assert.deepStrictEqual([...R.PROFILI], K.profili);
  assert.deepStrictEqual([...R.APP_SEMPRE], K.app_sempre);
  assert.deepStrictEqual(Object.fromEntries(Object.entries(R.APP_PROFILO).map(([k, v]) => [k, [...v]])), K.app_profilo);
  assert.deepStrictEqual([...R.PORTE_COMUNI], K.porte_comuni);
  assert.deepStrictEqual(R.PORTE_COMUNI.map((p) => [p, ...R.servizioPorta(p)]), K.porte);
  assert.deepStrictEqual([R.COLONNE_RETI_SALVATE, R.COLONNE_INFO, R.COLONNE_DISPOSITIVI, R.COLONNE_PORTE, R.COLONNE_PING].map((c) => [...c]),
    [K.colonne_reti_salvate, K.colonne_info, K.colonne_dispositivi, K.colonne_porte, K.colonne_ping]);
  assert.equal(R.LIVELLI, K.livelli);
  assert.equal(R.PERSA, K.persa);
  assert.equal(R.NOTA_PASSWORD, K.nota_password);
  assert.equal(R.NOTA_RAPPORTO, K.nota_rapporto);
  // le 20 porte del contratto (studio/docs/PROTOCOLLO_POLPO_LINK.md)
  assert.deepStrictEqual([...R.PORTE_COMUNI], [21, 22, 23, 25, 53, 80, 110, 139, 143, 443, 445, 515, 548, 554, 631, 1883, 3389, 8080, 8443, 9100]);
});

test("rete: nomi di rete, password, indirizzi e nomi controllati prima dell'invio", () => {
  confronta(C.ssid, (c) => J({ r: R.erroreSsid(D(c.in)), nome: R.nomeRete(D(c.in)) }), (c) => ({ r: c.r, nome: c.nome }));
  const n = confronta(C.password, (c) => R.errorePassword(D(c.in)));
  assert.ok(n > 200);
  confronta(C.ipv4, (c) => ({ r: R.normalizzaIpv4(D(c.in)), privato: R.ipPrivato(D(c.in)) }), (c) => ({ r: c.r, privato: c.privato }));
  confronta(C.host, (c) => J({ r: R.normalizzaHost(D(c.in)), errore: R.erroreHost(D(c.in)) }), (c) => ({ r: c.r, errore: c.errore }));
  confronta(C.stesso_24, (c) => R.stesso24(D(c.a), D(c.b)));
  confronta(C.maschere, (c) => ({ prefisso: R.prefisso(D(c.mask)), sottorete: R.sottorete(D(c.ip), D(c.mask)) }), (c) => ({ prefisso: c.prefisso, sottorete: c.sottorete }));
});

test("rete: argomenti di net.save, net.connect, net.ping, net.dns, net.ports e ui.profile", () => {
  const n = confronta(C.salva, (c) => esito(() => R.argomentiSalva(D(c.ssid), D(c.password), D(c.mine))));
  assert.ok(n > 200 && C.salva.some((c) => "ok" in c.r) && C.salva.some((c) => "errore" in c.r));
  // un errore non ripete mai la password
  for (const c of C.salva) if ("errore" in c.r && typeof c.password === "string" && c.password.length >= 3) assert.ok(!c.r.errore.msg.includes(c.password), c.r.errore.msg);
  confronta(C.rete, (c) => esito(() => R.argomentiRete(D(c.ssid))));
  confronta(C.ping, (c) => esito(() => R.argomentiPing(D(c.host), D(c.quante))));
  confronta(C.dns, (c) => esito(() => R.argomentiDns(D(c.nome))));
  confronta(C.porte, (c) => esito(() => R.argomentiPorte(D(c.ip))));
  confronta(C.argomenti_profilo, (c) => esito(() => R.argomentiProfilo(D(c.p))));
});

test("rete: reti salvate e informazioni sulla rete", () => {
  confronta(C.salvate, (c) => {
    const r = R.retiSalvate(D(c.d));
    return J({ r, righe: R.righeRetiSalvate(r, D(c.collegata)) });
  }, (c) => ({ r: c.r, righe: c.righe }));
  // una password, se mai arrivasse dal Polpo, non entra
  assert.deepStrictEqual(R.retiSalvate({ networks: [{ ssid: "Casa", mine: true, password: "segreta123" }] }), [{ ssid: "Casa", mine: true }]);
  const n = confronta(C.info, (c) => {
    const i = R.info(D(c.d), c.sim);
    return J({ r: i, righe: R.righeInfo(i), scoperta: R.scopertaPossibile(i), intervallo: R.intervalloScoperta(i), segnale: R.segnale(i.rssi) });
  }, (c) => ({ r: c.r, righe: c.righe, scoperta: c.scoperta, intervallo: c.intervallo, segnale: c.segnale }));
  assert.ok(n > 150);
});

test("rete: dispositivi della tua rete e servizi", () => {
  confronta(C.servizi, (c) => J(R.nomeServizio(D(c.in))));
  confronta(C.scoperte, (c) => {
    const lista = R.dispositivi(D(c.d));
    const i = D(c.info);
    return J({ r: lista, righe: R.righeDispositivi(lista, i), tipi: lista.map((v) => R.tipoDispositivo(v, i)), servizi: lista.map(R.testoServizi) });
  }, (c) => ({ r: c.r, righe: c.righe, tipi: c.tipi, servizi: c.servizi }));
});

test("rete: porte comuni, ping (con il grafico) e DNS", () => {
  confronta(C.porte_aperte, (c) => {
    const p = R.porte(D(c.d));
    return J({ r: p, righe: R.righePorte(p), testo: R.testoPorte(c.ip, p) });
  }, (c) => ({ r: c.r, righe: c.righe, testo: c.testo }));
  const n = confronta(C.pings, (c) => {
    const p = R.ping(D(c.d), D(c.host), c.sim);
    return J({ r: p, statistiche: R.statistichePing(p.replies), testo: R.testoPing(p), righe: R.righePing(p.replies), grafico: R.graficoPing(p.replies), punti: R.puntiPing(p.replies) });
  }, (c) => ({ r: c.r, statistiche: c.statistiche, testo: c.testo, righe: c.righe, grafico: c.grafico, punti: c.punti }));
  assert.ok(n > 150);
  confronta(C.dns_risposte, (c) => {
    const a = R.indirizziDns(D(c.d));
    return J({ r: a, testo: R.testoDns(c.nome, a) });
  }, (c) => ({ r: c.r, testo: c.testo }));
});

test("rete: errori del Polpo spiegati, profili della Home", () => {
  confronta(C.errori, (c) => J(R.spiegaErrore(c.cmd, c.codice, D(c.msg))));
  confronta(C.motivi, (c) => R.motivoRifiuto(D(c.msg)));
  confronta(C.profili_risposte, (c) => J(R.profilo(D(c.d))));
  confronta(C.profili, (c) => J({ nome: R.nomeProfilo(D(c.p)), app: R.appProfilo(D(c.p)), testo: R.testoProfilo(D(c.p)) }), (c) => ({ nome: c.nome, app: c.app, testo: c.testo }));
});

test("rete: rapporto in testo (senza password)", () => {
  const n = confronta(C.rapporti, (c) => J(R.testoRapporto(D(c.info), D(c.lista), { creato: c.creato, firmware: D(c.firmware), porteAperte: D(c.porte), ping: D(c.ping), simulato: c.simulato })));
  assert.ok(n > 50);
  for (const c of C.rapporti) assert.ok(!String(c.r).includes("non-deve-uscire"));
  confronta(C.nomi_file, (c) => R.nomeFileRapporto(c.quando, c.est));
});
