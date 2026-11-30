// Rete del Polpo: la parte pura (controlli prima dell'invio, tabelle, ping, porte, profili della Home, rapporto).
// Copia JavaScript di studio/polpo_studio/protocols/rete.py, con gli stessi risultati (casi di prova generati da
// site/tests/studio/casi/genera_rete.py). Dalla 0.8.0 il Polpo si collega alle reti Wi-Fi salvate e offre alcuni
// strumenti di rete (net.* e ui.profile, vedi studio/docs/PROTOCOLLO_POLPO_LINK.md): le regole le fa rispettare il
// Polpo (scoperta dei dispositivi e porte comuni solo sulla tua rete privata, nel /24 del Polpo; ping e DNS ovunque).
// Le password vanno al Polpo una volta sola e non tornano mai indietro: qui si controllano e non si conservano.
import { leggibile, normalizzaBssid } from "./wids.js";

export const MAX_SSID_BYTE = 32;
export const MIN_PASSWORD = 8; // caratteri (WPA2/WPA3); vuota = rete aperta
export const MAX_PASSWORD = 63;
export const MAX_RETI = 8; // reti salvate sul Polpo
export const MAX_DISPOSITIVI = 64; // risposta di net.discover
export const MAX_SERVIZI = 16; // servizi tenuti per dispositivo
export const MAX_DNS = 4; // server DNS mostrati in net.info
export const MAX_INDIRIZZI = 16; // indirizzi tenuti dalla risposta di net.dns
export const MIN_PING = 1;
export const MAX_PING = 10;
export const PING_PREDEFINITO = 4;
export const MAX_MS = 60000; // un tempo di risposta oltre questo valore non è credibile
export const MAX_HOST = 253;

export const PROFILI = Object.freeze(["tutto", "radio", "rete", "casa"]);
export const APP_SEMPRE = Object.freeze(["File", "Diagnostica", "Impostazioni", "Info"]);
// Le app di ogni profilo della Home (come le elenca il contratto); «tutto» le mostra tutte.
export const APP_PROFILO = Object.freeze({
  tutto: Object.freeze([]),
  radio: Object.freeze(["Infrarossi", "Radio 433 MHz", "NFC", "GPIO e I2C", "Script"]),
  rete: Object.freeze(["Wi-Fi", "Bluetooth", "Rete", "BadUSB"]),
  casa: Object.freeze(["Infrarossi", "Radio 433 MHz", "Rete", "Script"]),
});
const NOMI_PROFILO = { tutto: "Tutto", radio: "Radio", rete: "Rete", casa: "Casa" };

// Le 20 porte comuni che il Polpo prova (solo un tentativo di collegamento TCP, nessun dato inviato): numero, nome,
// che cos'è, e per alcune un consiglio per i dispositivi tuoi.
const PORTE_TABELLA = [
  [21, "FTP", "trasferimento di file", "senza cifratura: le password passano in chiaro"],
  [22, "SSH", "accesso remoto cifrato (terminale)", null],
  [23, "Telnet", "accesso remoto", "senza cifratura: se non lo usi, spegnilo nelle impostazioni del dispositivo"],
  [25, "SMTP", "invio di posta", null],
  [53, "DNS", "risoluzione dei nomi (di solito il router)", null],
  [80, "HTTP", "pagina web senza cifratura (spesso il pannello del dispositivo)", null],
  [110, "POP3", "ricezione di posta", null],
  [139, "NetBIOS", "condivisione di file di Windows (vecchia)", null],
  [143, "IMAP", "posta", null],
  [443, "HTTPS", "pagina web cifrata", null],
  [445, "SMB", "condivisione di file (Windows, NAS)", null],
  [515, "LPD", "stampa (protocollo vecchio)", null],
  [548, "AFP", "condivisione di file Apple", null],
  [554, "RTSP", "video in diretta (telecamere)", "controlla che la telecamera abbia una password tua, non quella di fabbrica"],
  [631, "IPP", "stampa via rete (IPP, AirPrint)", null],
  [1883, "MQTT", "domotica (sensori, Home Assistant)", null],
  [3389, "RDP", "desktop remoto di Windows", "se non lo usi, spegnilo: è tra i servizi più presi di mira"],
  [8080, "HTTP-alt", "pannello web su una porta alternativa", null],
  [8443, "HTTPS-alt", "pannello web cifrato su una porta alternativa", null],
  [9100, "JetDirect", "stampa diretta (stampanti di rete)", null],
];
export const PORTE_COMUNI = Object.freeze(PORTE_TABELLA.map((p) => p[0]));
const PORTA = new Map(PORTE_TABELLA.map((p) => [p[0], p]));

// Nomi dei servizi: le etichette brevi che dà il firmware 0.8.0 («stampante», «web»…) e i tipi annunciati in mDNS
// (senza «_» e senza «._tcp.local»), se un dispositivo li riporta così.
const SERVIZI = new Map(Object.entries({
  stampante: "Stampante", chromecast: "Chromecast", condivisione: "Condivisione di file", spotify: "Spotify Connect", web: "Pagina web",
  upnp: "UPnP", router: "Router", multimediale: "Lettore multimediale (UPnP)",
  googlecast: "Chromecast", ipp: "Stampa (IPP)", ipps: "Stampa (IPP)", printer: "Stampa (LPD)", "pdl-datastream": "Stampa diretta",
  airplay: "AirPlay", raop: "AirPlay (audio)", smb: "Condivisione di file (SMB)", afpovertcp: "Condivisione di file Apple",
  nfs: "Condivisione di file (NFS)", http: "Pagina web", https: "Pagina web cifrata", ssh: "Accesso remoto (SSH)", "sftp-ssh": "File via SSH",
  workstation: "Computer", "device-info": "Informazioni del dispositivo", hap: "HomeKit", homekit: "HomeKit", "spotify-connect": "Spotify Connect",
  scanner: "Scanner", uscan: "Scanner", uscans: "Scanner", mqtt: "MQTT (domotica)", "home-assistant": "Home Assistant", esphomelib: "ESPHome",
  arduino: "Arduino", matter: "Matter", matterc: "Matter", "companion-link": "Dispositivo Apple", "sleep-proxy": "Apple (riposo)",
  daap: "Musica condivisa", rtsp: "Video in diretta (RTSP)", "amzn-wplay": "Amazon (Fire TV, Echo)", sonos: "Sonos",
}));
const STAMPA = new Set(["stampante", "ipp", "ipps", "printer", "pdl-datastream"]);
const SCHERMI = new Set(["chromecast", "multimediale", "spotify", "googlecast", "airplay", "raop", "amzn-wplay", "sonos", "spotify-connect"]);
const ARCHIVI = new Set(["condivisione", "smb", "afpovertcp", "nfs"]);

export const COLONNE_RETI_SALVATE = Object.freeze(["Rete", "Tua", "Stato"]);
export const COLONNE_INFO = Object.freeze(["Cosa", "Valore"]);
export const COLONNE_DISPOSITIVI = Object.freeze(["IP", "Nome", "Servizi", "MAC"]);
export const COLONNE_PORTE = Object.freeze(["Porta", "Servizio", "Che cos'è"]);
export const COLONNE_PING = Object.freeze(["N.", "Tempo"]);
export const LIVELLI = "▁▂▃▄▅▆▇█"; // il grafico di testo del ping, dal più veloce al più lento
export const PERSA = "×";

export const NOTA_PASSWORD = "La password va al Polpo una volta sola e non torna mai indietro: Polpo Studio non la conserva. Sul Polpo resta "
  + "nella sua memoria interna, non cifrata: chi ha il Polpo in mano può usare le reti salvate.";
export const NOTA_RAPPORTO = "Il rapporto non contiene password: quelle delle reti restano sul Polpo e non escono mai. La scoperta e le porte "
  + "funzionano solo sulla tua rete privata, nel /24 del Polpo; per le porte il Polpo prova soltanto a collegarsi alle "
  + "20 porte comuni, senza inviare dati.";

const CONTROLLO = /[\x00-\x1f\x7f-\x9f]/;
const SURROGATO = /[\ud800-\udfff]/u; // solo quelli spaiati: una coppia valida è un carattere solo
const SPAZI = /^[ \t\r\n]+|[ \t\r\n]+$/g;
const IPV4 = /^(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})$/;
const ETICHETTA = /^[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?$/;
const NUMERI_E_PUNTI = /^[0-9.]+$/;
const SOLO_CIFRE = /^[0-9]+$/;
const ASCII = /^[\x00-\x7f]*$/;
const utf8 = new TextEncoder();

/** Un valore che il Polpo rifiuterebbe (o che non ha senso inviare): il messaggio spiega perché. */
export class ValoreNonValido extends Error {
  constructor(messaggio) {
    super(messaggio);
    this.name = "ValoreNonValido";
    this.tipo = "ValoreNonValido";
  }
}

// ---------------- piccoli strumenti ----------------

const oggetto = (v) => v !== null && typeof v === "object" && !Array.isArray(v);
const proprio = (o, k) => Object.prototype.hasOwnProperty.call(o, k);
const campo = (d, k) => (proprio(d, k) ? d[k] : undefined);
const togliSpazi = (s) => s.replace(SPAZI, "");
const testo = (v) => (typeof v === "string" ? v : "");
const caratteri = (s) => Array.from(s).length;
const plurale = (n, uno, tanti) => `${n} ${n === 1 ? uno : tanti}`;

/** Un numero intero nell'intervallo, altrimenti `predefinito` (i booleani non sono numeri). */
function intero(v, minimo, massimo, predefinito = 0) {
  if (typeof v !== "number" || !Number.isInteger(v) || v < minimo || v > massimo) return predefinito;
  return v + 0; // -0 diventa 0
}

/** Solo le lettere A-Z diventano minuscole (così Python e JavaScript danno lo stesso risultato). */
const minuscole = (s) => s.replace(/[A-Z]/g, (c) => c.toLowerCase());
/** La prima lettera maiuscola, se è una lettera a-z. */
const maiuscola = (s) => (/^[a-z]/.test(s) ? s[0].toUpperCase() + s.slice(1) : s);
const frase = (m) => maiuscola(m) + ".";

/** Il messaggio d'errore del Polpo, leggibile e senza il punto finale. */
function messaggio(msg) {
  let m = leggibile(togliSpazi(testo(msg)), 200);
  while (m.endsWith(".")) m = m.slice(0, -1);
  return m;
}

/** «Casa», con le virgolette; «senza nome» se manca. */
export function nomeRete(ssid) {
  const s = testo(ssid);
  return s ? `«${leggibile(s, 40)}»` : "senza nome";
}

// ---------------- controlli prima dell'invio ----------------

/** Perché il nome della rete non va bene (null se va bene). */
export function erroreSsid(ssid) {
  if (typeof ssid !== "string" || ssid === "") return "manca il nome della rete";
  if (SURROGATO.test(ssid)) return "il nome contiene caratteri rovinati";
  if (CONTROLLO.test(ssid)) return "il nome contiene caratteri di controllo (a capo, tabulazioni…)";
  if (utf8.encode(ssid).length > MAX_SSID_BYTE) return `il nome è più lungo di ${MAX_SSID_BYTE} byte (le lettere accentate contano per due)`;
  return null;
}

/** Perché la password non va bene (null se va bene; vuota = rete aperta). Il messaggio non la ripete mai. */
export function errorePassword(password) {
  if (typeof password !== "string") return "la password dev'essere un testo";
  if (password === "") return null;
  if (SURROGATO.test(password)) return "la password contiene caratteri rovinati";
  if (CONTROLLO.test(password)) return "la password contiene caratteri di controllo (a capo, tabulazioni…)";
  const n = caratteri(password);
  if (n < MIN_PASSWORD) return `la password è più corta di ${MIN_PASSWORD} caratteri (per una rete aperta lasciala vuota)`;
  if (n > MAX_PASSWORD) return `la password è più lunga di ${MAX_PASSWORD} caratteri`;
  if (utf8.encode(password).length > MAX_PASSWORD) return `la password è più lunga di ${MAX_PASSWORD} byte (le lettere accentate contano per due)`;
  return null;
}

/** Gli argomenti di net.save. Lancia ValoreNonValido (senza mai citare la password). Chi li usa li invia e li dimentica. */
export function argomentiSalva(ssid, password, mine) {
  const err = erroreSsid(ssid) ?? errorePassword(password);
  if (err !== null) throw new ValoreNonValido(frase(err));
  return { ssid, password, mine: mine === true };
}

/** Gli argomenti di net.connect e net.forget. */
export function argomentiRete(ssid) {
  const err = erroreSsid(ssid);
  if (err !== null) throw new ValoreNonValido(frase(err));
  return { ssid };
}

// ---------------- indirizzi e nomi ----------------

/** «192.168.1.1» (anche con spazi attorno) → «192.168.1.1»; null se non sono quattro numeri da 0 a 255, senza zeri iniziali. */
export function normalizzaIpv4(t) {
  if (typeof t !== "string") return null;
  const s = togliSpazi(t);
  const m = IPV4.exec(s);
  if (!m || m.slice(1).some((g) => Number(g) > 255)) return null;
  return s;
}

const ottetti = (ip) => ip.split(".").map(Number);

export function ipv4Numero(ip) {
  const [a, b, c, d] = ottetti(ip);
  return ((a * 256 + b) * 256 + c) * 256 + d;
}

/** Dentro 10.0.0.0/8, 172.16.0.0/12 o 192.168.0.0/16 (le reti private di casa e d'ufficio). */
export function ipPrivato(ip) {
  const n = normalizzaIpv4(ip);
  if (n === null) return false;
  const [a, b] = ottetti(n);
  return a === 10 || (a === 172 && b >= 16 && b <= 31) || (a === 192 && b === 168);
}

/** I due indirizzi stanno nello stesso /24 (i primi tre numeri uguali). */
export function stesso24(a, b) {
  const x = normalizzaIpv4(a), y = normalizzaIpv4(b);
  if (x === null || y === null) return false;
  const p = ottetti(x), q = ottetti(y);
  return p[0] === q[0] && p[1] === q[1] && p[2] === q[2];
}

/** «255.255.255.0» → 24; null se non è una maschera di rete (gli 1 tutti a sinistra). */
export function prefisso(maschera) {
  const m = normalizzaIpv4(maschera);
  if (m === null) return null;
  let x = 4294967295 - ipv4Numero(m) + 1; // deve essere una potenza di 2
  let zeri = 0;
  while (x > 1 && x % 2 === 0) { x /= 2; zeri += 1; }
  return x === 1 ? 32 - zeri : null;
}

/** «192.168.1.0/24», oppure "" se l'indirizzo o la maschera non vanno. */
export function sottorete(ip, maschera) {
  const i = normalizzaIpv4(ip), p = prefisso(maschera);
  if (i === null || p === null) return "";
  const m = ottetti(normalizzaIpv4(maschera));
  return ottetti(i).map((x, k) => x & m[k]).join(".") + `/${p}`;
}

/** Un indirizzo IPv4 oppure un nome (lettere senza accenti, cifre e «-», separati da punti), in minuscolo; null se non va. */
export function normalizzaHost(t) {
  if (typeof t !== "string") return null;
  let s = togliSpazi(t);
  const ip = normalizzaIpv4(s);
  if (ip !== null) return ip;
  if (s.endsWith(".")) s = s.slice(0, -1);
  if (!s || caratteri(s) > MAX_HOST) return null;
  const parti = s.split(".");
  if (!parti.every((p) => ETICHETTA.test(p))) return null;
  if (parti.every((p) => SOLO_CIFRE.test(p))) return null; // sembra un indirizzo IP scritto male
  return minuscole(s);
}

/** Perché non è un indirizzo o un nome a cui fare ping (null se va bene). */
export function erroreHost(t) {
  if (normalizzaHost(t) !== null) return null;
  const s = togliSpazi(testo(t));
  if (!s) return "scrivi un indirizzo IP o un nome (es. 192.168.1.1 o esempio.it)";
  if (NUMERI_E_PUNTI.test(s)) return "indirizzo IP non valido: quattro numeri da 0 a 255 separati da punti (es. 192.168.1.1)";
  if (!ASCII.test(s)) return "solo lettere senza accenti, cifre, «-» e «.» (per un nome con accenti usa la forma xn--…)";
  if (s.length > MAX_HOST + 1) return `nome troppo lungo (al massimo ${MAX_HOST} caratteri)`;
  return "nome non valido: lettere, cifre e «-», separati da punti (es. esempio.it)";
}

/** Gli argomenti di net.ping. */
export function argomentiPing(host, quante = PING_PREDEFINITO) {
  const h = normalizzaHost(host);
  if (h === null) throw new ValoreNonValido(frase(erroreHost(host) || ""));
  const n = intero(quante, MIN_PING, MAX_PING, -1);
  if (n < 0) throw new ValoreNonValido(`Quante volte: da ${MIN_PING} a ${MAX_PING}.`);
  return { host: h, count: n };
}

/** Gli argomenti di net.dns: un nome, non un indirizzo. */
export function argomentiDns(nome) {
  if (normalizzaIpv4(nome) !== null) throw new ValoreNonValido("Per il DNS scrivi un nome (es. esempio.it), non un indirizzo IP.");
  const h = normalizzaHost(nome);
  if (h === null) throw new ValoreNonValido(frase(erroreHost(nome) || ""));
  return { name: h };
}

/** Gli argomenti di net.ports: l'indirizzo IP di un dispositivo (le regole le controlla il Polpo). */
export function argomentiPorte(ip) {
  const n = normalizzaIpv4(ip);
  if (n === null) throw new ValoreNonValido("Scrivi l'indirizzo IP di un dispositivo (es. 192.168.1.20).");
  return { ip: n };
}

// ---------------- reti salvate e informazioni ----------------

/**
 * La risposta di net.saved: [{ssid, mine}], al più 8, senza doppioni. Qualunque altro campo (una password, se mai
 * arrivasse) è ignorato e non entra in Polpo Studio.
 */
export function retiSalvate(d) {
  const lista = oggetto(d) ? campo(d, "networks") : undefined;
  const out = [];
  for (const x of Array.isArray(lista) ? lista : []) {
    if (!oggetto(x)) continue;
    const ssid = campo(x, "ssid");
    if (typeof ssid !== "string" || ssid === "" || out.some((r) => r.ssid === ssid)) continue;
    out.push({ ssid, mine: campo(x, "mine") === true });
    if (out.length === MAX_RETI) break;
  }
  return out;
}

/** Le righe della tabella delle reti salvate (vedi COLONNE_RETI_SALVATE). */
export function righeRetiSalvate(reti, collegata = "") {
  return reti.map((r) => [leggibile(r.ssid, 40), r.mine ? "sì" : "", collegata && r.ssid === collegata ? "collegato" : ""]);
}

/** La risposta di net.info (e di net.connect), con i campi controllati. */
export function info(d, simulato = false) {
  const o = oggetto(d) ? d : {};
  const dns = campo(o, "dns");
  const server = [];
  for (const x of Array.isArray(dns) ? dns : []) {
    const n = normalizzaIpv4(x);
    if (n !== null && !server.includes(n)) server.push(n);
  }
  return {
    connected: campo(o, "connected") === true,
    ssid: testo(campo(o, "ssid")),
    bssid: normalizzaBssid(campo(o, "bssid")) || "",
    channel: intero(campo(o, "channel"), 0, 14),
    rssi: intero(campo(o, "rssi"), -127, 20),
    ip: normalizzaIpv4(campo(o, "ip")) || "",
    mask: normalizzaIpv4(campo(o, "mask")) || "",
    gateway: normalizzaIpv4(campo(o, "gateway")) || "",
    dns: server.slice(0, MAX_DNS),
    mac: normalizzaBssid(campo(o, "mac")) || "",
    mine: campo(o, "mine") === true,
    simulated: !!simulato || campo(o, "simulated") === true,
  };
}

export function qualitaSegnale(rssi) {
  if (!rssi) return "";
  if (rssi >= -50) return "ottimo";
  if (rssi >= -60) return "buono";
  if (rssi >= -70) return "discreto";
  if (rssi >= -80) return "debole";
  return "molto debole";
}

/** «-48 dBm (ottimo)», oppure «—». */
export const segnale = (rssi) => (rssi ? `${rssi} dBm (${qualitaSegnale(rssi)})` : "—");

/**
 * null se il Polpo può cercare dispositivi e porte sulla rete a cui è collegato; altrimenti il perché (le stesse regole
 * che applica il Polpo, che resta l'unico a decidere).
 */
export function scopertaPossibile(i) {
  if (!i.connected) return "il Polpo non è collegato a nessuna rete: collegalo a una rete salvata";
  if (!i.mine) return `la rete ${nomeRete(i.ssid)} non è salvata come tua: dispositivi e porte si cercano solo sulla tua rete`;
  if (!i.ip) return "il Polpo non ha ancora un indirizzo IP";
  if (!ipPrivato(i.ip)) return `l'indirizzo del Polpo (${i.ip}) non è privato: si cerca solo nelle reti private (10.x, 172.16–31.x, 192.168.x)`;
  return null;
}

/** «192.168.1.1–254»: gli indirizzi che il Polpo prova (il /24 in cui sta); "" se non ha un indirizzo. */
export function intervalloScoperta(i) {
  if (!i.ip) return "";
  const [a, b, c] = ottetti(i.ip);
  return `${a}.${b}.${c}.1–254`;
}

/** Le righe del riquadro delle informazioni sulla rete (vedi COLONNE_INFO). */
export function righeInfo(i) {
  const mac = ["Indirizzo MAC del Polpo", i.mac || "—"];
  if (!i.connected) return [["Stato", "non collegato a nessuna rete"], mac];
  const p = prefisso(i.mask);
  let rete = sottorete(i.ip, i.mask);
  if (rete) rete += " · " + (ipPrivato(i.ip) ? "privata" : "non privata");
  return [
    ["Stato", "collegato"],
    ["Rete", nomeRete(i.ssid)],
    ["Tua", i.mine ? "sì" : "no"],
    ["Router (BSSID)", i.bssid || "—"],
    ["Canale", i.channel ? String(i.channel) : "—"],
    ["Segnale", segnale(i.rssi)],
    ["Indirizzo del Polpo", i.ip || "—"],
    ["Maschera di rete", p !== null ? `${i.mask} (/${p})` : i.mask || "—"],
    ["Sottorete", rete || "—"],
    ["Router (gateway)", i.gateway || "—"],
    ["DNS", i.dns.join(", ") || "—"],
    mac,
  ];
}

// ---------------- dispositivi della tua rete ----------------

function servizioChiave(s) {
  let k = minuscole(togliSpazi(s));
  for (const fine of [".local.", ".local"]) if (k.endsWith(fine)) k = k.slice(0, -fine.length);
  for (const fine of ["._tcp", "._udp"]) if (k.endsWith(fine)) k = k.slice(0, -fine.length);
  return k.startsWith("_") ? k.slice(1) : k;
}

/** «_ipp._tcp.local» → «Stampa (IPP)»; «ssdp:Linux UPnP/1.0» → «UPnP: Linux UPnP/1.0»; gli altri come arrivano. */
export function nomeServizio(s) {
  const t = togliSpazi(testo(s));
  const k = servizioChiave(t);
  if (SERVIZI.has(k)) return SERVIZI.get(k);
  if (k.startsWith("ssdp:")) {
    const resto = togliSpazi(t.slice(5));
    return resto ? "UPnP: " + leggibile(resto, 40) : "UPnP";
  }
  if (k.includes("upnp")) return "UPnP: " + leggibile(t, 40);
  return leggibile(t, 40) || "?";
}

function dispositivo(x) {
  if (!oggetto(x)) return null;
  const ip = normalizzaIpv4(campo(x, "ip"));
  if (ip === null) return null;
  const servizi = [];
  const lista = campo(x, "services");
  for (const s of Array.isArray(lista) ? lista : []) {
    if (typeof s === "string" && togliSpazi(s) && !servizi.includes(s)) servizi.push(s);
  }
  return { ip, mac: normalizzaBssid(campo(x, "mac")) || "", name: testo(campo(x, "name")), services: servizi.slice(0, MAX_SERVIZI) };
}

/** La risposta di net.discover: i dispositivi con un indirizzo valido, al più 64, uno per indirizzo, in ordine di indirizzo. */
export function dispositivi(d) {
  const lista = oggetto(d) ? campo(d, "devices") : undefined;
  const out = [];
  const visti = new Set();
  for (const x of Array.isArray(lista) ? lista : []) {
    const v = dispositivo(x);
    if (v === null || visti.has(v.ip)) continue;
    visti.add(v.ip);
    out.push(v);
    if (out.length === MAX_DISPOSITIVI) break;
  }
  return out.sort((a, b) => ipv4Numero(a.ip) - ipv4Numero(b.ip));
}

/** Che cosa sembra: «router», «questo Polpo», «stampante», «TV o casse», «archivio di rete (NAS) o computer», oppure "". */
export function tipoDispositivo(v, i = null) {
  if (i && i.ip && v.ip === i.ip) return "questo Polpo";
  if (i && i.gateway && v.ip === i.gateway) return "router";
  const chiavi = v.services.map(servizioChiave);
  if (chiavi.includes("router")) return "router";
  if (chiavi.some((k) => STAMPA.has(k))) return "stampante";
  if (chiavi.some((k) => SCHERMI.has(k))) return "TV o casse";
  if (chiavi.some((k) => ARCHIVI.has(k))) return "archivio di rete (NAS) o computer";
  return "";
}

export function testoServizi(v) {
  const nomi = [];
  for (const s of v.services) {
    const n = nomeServizio(s);
    if (!nomi.includes(n)) nomi.push(n);
  }
  return nomi.join(", ") || "—";
}

/** Le righe della tabella dei dispositivi (vedi COLONNE_DISPOSITIVI). */
export function righeDispositivi(lista, i = null) {
  return lista.map((v) => {
    const nome = leggibile(v.name, 40) || "(senza nome)";
    const tipo = tipoDispositivo(v, i);
    return [v.ip, tipo ? `${nome} · ${tipo}` : nome, testoServizi(v), v.mac || "—"];
  });
}

// ---------------- porte comuni ----------------

/** La risposta di net.ports: [{port, service}] senza doppioni, in ordine di numero. */
export function porte(d) {
  const lista = oggetto(d) ? campo(d, "open") : undefined;
  const out = new Map();
  for (const x of Array.isArray(lista) ? lista : []) {
    if (!oggetto(x)) continue;
    const p = intero(campo(x, "port"), 1, 65535);
    if (p && !out.has(p)) out.set(p, { port: p, service: testo(campo(x, "service")) });
  }
  return [...out.keys()].sort((a, b) => a - b).map((p) => out.get(p)).slice(0, PORTE_COMUNI.length);
}

/** Il nome e la spiegazione di una porta; per una fuori dall'elenco, il nome che ha dato il Polpo. */
export function servizioPorta(porta, servizio = "") {
  const p = PORTA.get(porta);
  if (p) {
    const [, nome, cosa, attenzione] = p;
    return [nome, attenzione !== null ? `${cosa} — attenzione: ${attenzione}` : cosa];
  }
  return [leggibile(testo(servizio), 24) || "?", "porta fuori dall'elenco delle 20 comuni"];
}

/** Le righe della tabella delle porte aperte (vedi COLONNE_PORTE). */
export const righePorte = (aperte) => aperte.map((p) => [String(p.port), ...servizioPorta(p.port, p.service)]);

/** «80 (HTTP), 631 (IPP)». */
export const elencoPorte = (aperte) => aperte.map((p) => `${p.port} (${servizioPorta(p.port, p.service)[0]})`).join(", ");

export function testoPorte(ip, aperte) {
  const n = aperte.length, tot = PORTE_COMUNI.length;
  if (!n) return `Su ${ip} nessuna delle ${tot} porte comuni è aperta.`;
  return `Su ${ip} ${n === 1 ? "è aperta" : "sono aperte"} ${n} delle ${tot} porte comuni: ${elencoPorte(aperte)}.`;
}

// ---------------- ping ----------------

function ms(v) {
  if (typeof v !== "number" || Number.isNaN(v) || v < 0 || v > MAX_MS) return null;
  return Number.isInteger(v) ? v + 0 : Math.floor(v + 0.5);
}

/** La risposta di net.ping: l'indirizzo e le risposte (ms null se persa), al più 10. */
export function ping(d, host = "", simulato = false) {
  const o = oggetto(d) ? d : {};
  const lista = campo(o, "replies");
  const risposte = [];
  for (const [k, x0] of (Array.isArray(lista) ? lista : []).entries()) {
    if (risposte.length === MAX_PING) break;
    const x = oggetto(x0) ? x0 : {};
    risposte.push({ seq: intero(campo(x, "seq"), 0, 0xffff, k + 1), ms: ms(campo(x, "ms")) });
  }
  return { host: testo(host), ip: normalizzaIpv4(campo(o, "ip")) || "", replies: risposte, simulated: !!simulato || campo(o, "simulated") === true };
}

/** Inviati, ricevuti, persi (anche in percentuale), minimo, medio (in decimi di ms) e massimo. */
export function statistichePing(risposte) {
  const tempi = risposte.filter((r) => r.ms !== null).map((r) => r.ms);
  const inviati = risposte.length, ricevuti = tempi.length;
  const persi = inviati - ricevuti;
  const somma = tempi.reduce((a, b) => a + b, 0);
  return {
    inviati, ricevuti, persi,
    percento_persi: inviati ? Math.floor((200 * persi + inviati) / (2 * inviati)) : 0,
    min: ricevuti ? Math.min(...tempi) : null,
    medio_decimi: ricevuti ? Math.floor((20 * somma + ricevuti) / (2 * ricevuti)) : null,
    max: ricevuti ? Math.max(...tempi) : null,
  };
}

const decimi = (t) => `${Math.floor(t / 10)},${t % 10}`;

function destinazione(p) {
  if (p.host && p.ip && p.host !== p.ip) return `${leggibile(p.host, 60)} (${p.ip})`;
  return leggibile(p.host, 60) || p.ip || "?";
}

/** «3 risposte su 4 da esempio.it (203.0.113.10) · perse 1 (25%) · minimo 21 ms · medio 23,7 ms · massimo 26 ms». */
export function testoPing(p) {
  const s = statistichePing(p.replies);
  const dove = destinazione(p);
  if (!s.inviati) return "Nessun risultato.";
  if (!s.ricevuti) return `Nessuna risposta da ${dove} su ${plurale(s.inviati, "tentativo", "tentativi")} (tutte perse).`;
  return [
    `${plurale(s.ricevuti, "risposta", "risposte")} su ${s.inviati} da ${dove}`, `perse ${s.persi} (${s.percento_persi}%)`,
    `minimo ${s.min} ms`, `medio ${decimi(s.medio_decimi)} ms`, `massimo ${s.max} ms`,
  ].join(" · ");
}

/** Le righe della tabella del ping (vedi COLONNE_PING). */
export const righePing = (risposte) => risposte.map((r) => [String(r.seq), r.ms !== null ? `${r.ms} ms` : "persa"]);

/**
 * Il ping in una riga di testo: una barretta per risposta, dalla più veloce (▁) alla più lenta (█), «×» per una persa;
 * se sono tutte uguali, barrette a metà. Es. «▂▃×▁█».
 */
export function graficoPing(risposte) {
  const tempi = risposte.filter((r) => r.ms !== null).map((r) => r.ms);
  const mn = tempi.length ? Math.min(...tempi) : 0, mx = tempi.length ? Math.max(...tempi) : 0;
  return risposte.map((r) => {
    if (r.ms === null) return PERSA;
    if (mx === mn) return LIVELLI[3];
    return LIVELLI[Math.floor((14 * (r.ms - mn) + mx - mn) / (2 * (mx - mn)))];
  }).join("");
}

/** Per il grafico a linee: ogni risposta con la sua altezza (0…1 rispetto alla più lenta; null se persa). */
export function puntiPing(risposte) {
  const tempi = risposte.filter((r) => r.ms !== null).map((r) => r.ms);
  const mx = tempi.length ? Math.max(...tempi) : 0;
  return risposte.map((r) => ({ seq: r.seq, ms: r.ms, frazione: r.ms === null ? null : mx ? r.ms / mx : 0 }));
}

// ---------------- DNS ----------------

/** La risposta di net.dns: gli indirizzi IPv4 validi, senza doppioni. */
export function indirizziDns(d) {
  const lista = oggetto(d) ? campo(d, "addresses") : undefined;
  const out = [];
  for (const x of Array.isArray(lista) ? lista : []) {
    const n = normalizzaIpv4(x);
    if (n !== null && !out.includes(n)) out.push(n);
  }
  return out.slice(0, MAX_INDIRIZZI);
}

export function testoDns(nome, indirizzi) {
  const n = leggibile(nome, 60);
  return indirizzi.length ? `${n} → ${indirizzi.join(", ")}` : `${n}: nessun indirizzo trovato.`;
}

// ---------------- errori spiegati ----------------

const NON_TUA = ["come tua", "non è tua", "non tua", "come mia", "non è mia", "non mia", "propria", "not mine", "not yours", "mine"];

/** Di che tipo è il rifiuto (denied) del Polpo, dal suo messaggio: non_collegato, non_tua, non_privata, fuori_rete o altro. */
export function motivoRifiuto(msg) {
  const m = minuscole(testo(msg));
  if (m.includes("non collegat") || m.includes("non è collegat") || m.includes("not connected")) return "non_collegato";
  if (NON_TUA.some((k) => m.includes(k))) return "non_tua";
  if (m.includes("privat") || m.includes("pubblic") || m.includes("public")) return "non_privata";
  if (m.includes("/24") || m.includes("sottorete") || m.includes("subnet") || m.includes("fuori")) return "fuori_rete";
  return "altro";
}

const CONSIGLIO_RIFIUTO = {
  non_collegato: "Collega prima il Polpo a una rete salvata.",
  non_tua: "Dispositivi e porte si cercano solo sulla tua rete: se questa rete è tua, dimenticala e salvala di nuovo con «È una rete mia».",
  non_privata: "Funziona solo dentro una rete privata (10.x, 172.16–31.x, 192.168.x): niente indirizzi pubblici.",
  fuori_rete: "Si possono controllare solo i dispositivi del /24 in cui sta il Polpo (per esempio da 192.168.1.1 a 192.168.1.254).",
  altro: "Regole: solo sulla tua rete, privata, nel /24 in cui sta il Polpo.",
};

/** Un errore del Polpo a un comando net.* o ui.profile, spiegato (il messaggio del Polpo resta citato). */
export function spiegaErrore(cmd, codice, msg = "") {
  const m = messaggio(msg);
  if (codice === "unknown_cmd") return "Questo Polpo non ha gli strumenti di rete: aggiorna il firmware alla 0.8.0 o più recente.";
  if (codice === "denied") {
    if (cmd === "net.save") return "Rifiutato sullo schermo del Polpo: la rete non è stata salvata.";
    if (cmd === "net.discover" || cmd === "net.ports") return (m ? `Il Polpo non lo fa: ${m}.` : "Il Polpo non lo fa.") + " " + CONSIGLIO_RIFIUTO[motivoRifiuto(msg)];
    return m ? `Rifiutato sul Polpo: ${m}.` : "Rifiutato sul Polpo.";
  }
  if (codice === "busy") {
    const testa = m ? `Il Polpo è occupato: ${m}.` : "Il Polpo è occupato.";
    if (cmd === "net.connect" || minuscole(m).includes("sentinella") || minuscole(m).includes("sentinel")) {
      return testa + " La Sentinella Wi-Fi e il collegamento a una rete non vanno insieme: spegni la Sentinella (modulo Sentinella Wi-Fi) e riprova.";
    }
    return testa + " Riprova tra poco.";
  }
  if (codice === "io_error") {
    if (cmd === "net.connect") {
      const testa = m ? `Collegamento non riuscito: ${m}.` : "Collegamento non riuscito.";
      const basso = minuscole(m);
      if (basso.includes("password")) return testa + " Controlla la password: dimentica la rete e salvala di nuovo.";
      if (basso.includes("assente") || basso.includes("trovat") || basso.includes("not found") || basso.includes("absent")) return testa + " La rete non si sente: avvicina il Polpo al router.";
      return testa;
    }
    return m ? maiuscola(m) + "." : "Errore del Polpo.";
  }
  if (codice === "too_large" && cmd === "net.save") return `Sul Polpo ci sono già ${MAX_RETI} reti salvate: dimenticane una.`;
  if (codice === "bad_args") return m ? `Valore non accettato dal Polpo: ${m}.` : "Valore non accettato dal Polpo.";
  if (codice === "timeout") return "Il Polpo non ha risposto in tempo.";
  if (!m) return `Errore del Polpo (${leggibile(testo(codice), 24)}).`;
  return maiuscola(m) + ".";
}

// ---------------- profili della Home ----------------

/** La risposta di ui.profile: il profilo in uso e quelli che il Polpo conosce. */
export function profilo(d) {
  const o = oggetto(d) ? d : {};
  const lista = campo(o, "profiles");
  const noti = [];
  for (const x of Array.isArray(lista) ? lista : []) if (typeof x === "string" && x && !noti.includes(x)) noti.push(x);
  return { profile: testo(campo(o, "profile")), profiles: noti.length ? noti.slice(0, 16) : [...PROFILI] };
}

const profiloNoto = (p) => typeof p === "string" && proprio(APP_PROFILO, p);

export function nomeProfilo(p) {
  if (profiloNoto(p)) return NOMI_PROFILO[p];
  return leggibile(testo(p), 24) || "?";
}

/** Le app che la Home mostra con questo profilo (vuoto per «tutto», che le mostra tutte), più quelle che ci sono sempre. */
export function appProfilo(p) {
  if (!profiloNoto(p)) return [];
  return APP_PROFILO[p].length ? [...APP_PROFILO[p], ...APP_SEMPRE] : [];
}

/** «Radio: Infrarossi, Radio 433 MHz, NFC, GPIO e I2C, Script; sempre File, Diagnostica, Impostazioni e Info.» */
export function testoProfilo(p) {
  if (!profiloNoto(p)) return `Profilo «${nomeProfilo(p)}»: questa versione di Polpo Studio non lo conosce.`;
  if (!APP_PROFILO[p].length) return `${nomeProfilo(p)}: tutte le app.`;
  const sempre = APP_SEMPRE.slice(0, -1).join(", ") + " e " + APP_SEMPRE.at(-1);
  return `${nomeProfilo(p)}: ${APP_PROFILO[p].join(", ")}; sempre ${sempre}.`;
}

export function argomentiProfilo(p) {
  if (!profiloNoto(p)) throw new ValoreNonValido("Profilo sconosciuto: tutto, radio, rete o casa.");
  return { profile: p };
}

// ---------------- rapporto ----------------

/** Il rapporto in testo semplice: la rete (senza password), i dispositivi trovati, le porte controllate, il ping. */
export function testoRapporto(i, lista, { creato, firmware = "", porteAperte = null, ping: risultatoPing = null, simulato = false }) {
  const aperte = porteAperte || {};
  const righe = ["Rete — rapporto della mia rete", `Creato il ${creato}` + (firmware ? ` · Polpo: firmware ${leggibile(firmware, 40)}` : "")];
  if (simulato || (i && i.simulated) || (risultatoPing && risultatoPing.simulated)) righe.push("ATTENZIONE: dati SIMULATI (dal Polpo virtuale): non sono una rete vera.");
  righe.push("");
  if (!i || !i.connected) righe.push("Rete: il Polpo non era collegato a nessuna rete.");
  else {
    const parti = [`Rete: ${nomeRete(i.ssid)}` + (i.mine ? " (tua)" : " (non tua)")];
    const rete = sottorete(i.ip, i.mask);
    if (rete) parti.push(`sottorete ${rete}`);
    if (i.gateway) parti.push(`router ${i.gateway}`);
    if (i.ip) parti.push(`Polpo ${i.ip}`);
    righe.push(parti.join(" · "));
    const dettagli = [`Segnale ${segnale(i.rssi)}`];
    if (i.channel) dettagli.push(`canale ${i.channel}`);
    if (i.dns.length) dettagli.push(`DNS ${i.dns.join(", ")}`);
    righe.push(dettagli.join(" · "));
  }
  righe.push("", lista.length ? `Dispositivi trovati: ${lista.length}` : "Dispositivi: nessuno trovato (o ricerca non eseguita).");
  lista.forEach((v, k) => {
    const nome = leggibile(v.name, 40) || "(senza nome)";
    const tipo = tipoDispositivo(v, i);
    righe.push("", `${k + 1}. ${v.ip} · ${nome}` + (tipo ? ` (${tipo})` : ""), `   Servizi: ${testoServizi(v)} · MAC ${v.mac || "—"}`);
    if (proprio(aperte, v.ip)) {
      const a = aperte[v.ip];
      righe.push(a.length ? `   Porte aperte: ${elencoPorte(a)}` : "   Porte aperte: nessuna delle 20 comuni");
    }
  });
  const altre = Object.keys(aperte).filter((ip) => lista.every((v) => v.ip !== ip));
  altre.sort((a, b) => ipv4Numero(normalizzaIpv4(a) || "0.0.0.0") - ipv4Numero(normalizzaIpv4(b) || "0.0.0.0"));
  for (const ip of altre) righe.push("", testoPorte(ip, aperte[ip]));
  if (risultatoPing) {
    righe.push("", `Ping: ${testoPing(risultatoPing)}`);
    if (risultatoPing.replies.length) righe.push(`   ${graficoPing(risultatoPing.replies)}  (una barretta per risposta, dalla più veloce ▁ alla più lenta █; ${PERSA} = persa)`);
  }
  righe.push("", NOTA_RAPPORTO);
  return righe.join("\n") + "\n";
}

/** quando come «20261130-0942». */
export const nomeFileRapporto = (quando, estensione = "txt") => `rete-${quando}.${estensione}`;
