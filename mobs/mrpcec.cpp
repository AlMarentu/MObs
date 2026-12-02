// Bibliothek zur einfachen Verwendung serialisierbarer C++-Objekte
// für Datenspeicherung und Transport
//
// Copyright 2026 Matthias Lautner
//
// This is part of MObs https://github.com/AlMarentu/MObs.git
//
// MObs is free software: you can redistribute it and/or modify
// it under the terms of the GNU Lesser General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.

#include <unistd.h>
#include "mrpcec.h"
#include "xmlwriter.h"
#include "xmlparser.h"
#include "xmlout.h"
#include "aes.h"
#include "crypt.h"
#include "mrpcsession.h"
#include "encdata.h"


namespace mobs {

namespace {
class MrpcSessionLoginResult : virtual public mobs::ObjectBase {
public:
  ObjInit(MrpcSessionLoginResult);

  MemVar(u_int, sessId);
  MemVar(int, sessionReuseTime, USENULL);
  MemVar(int, sessionKeyValidTime, USENULL);
};

class MrpcSessionAuth : virtual public mobs::ObjectBase {
public:
  ObjInit(MrpcSessionAuth);

  MemVar(std::string, keyId);
  MemVar(std::string, login);
  MemVar(std::string, software);
  MemVar(std::string, hostname);
  MemVar(std::vector<u_char>, auth, USENULL);
};


class MrpcGetPublickey : virtual public mobs::ObjectBase {
public:
  ObjInit(MrpcGetPublickey);
  MemVar(std::string, pubkey);
};

class MrpcNewEphemeralKey : virtual public mobs::ObjectBase {
public:
  ObjInit(MrpcNewEphemeralKey);
  MemVar(std::vector<u_char>, key);
};


class MrpcSessionReturnError : virtual public mobs::ObjectBase {
public:
  ObjInit(MrpcSessionReturnError);
  MemVar(std::string, error); // Rückgabe für Fehlermeldungen. Wird nicht verschlüsselt!
};


}

#if 0
std::string MrpcSession::host() const
{
  auto pos = server.find(':');
  if (pos == std::string::npos)
    return server;
  return server.substr(0, pos);
}

std::string MrpcSession::port() const
{
  auto pos = server.find(':');
  if (pos == std::string::npos)
    return {};
  return server.substr(pos + 1);
}
#endif

void MrpcSession::clear() {
  sessionKey.clear();
  sessionId = 0;
  generated = 0;
  info.clear();
}

unsigned int MrpcSession::keyValid() const {
  if (not sessionId or sessionKey.empty())
    return 0;
  if (keyValidTime <= 0)
    return INT_MAX;
  auto now = time(nullptr);
  if (generated + keyValidTime <= now)
    return 0;
  return generated + keyValidTime - now;
}

bool MrpcSession::expired() const {
  if (not sessionId or sessionKey.empty())
    return true;
  if (keyValidTime <= 0 and sessionReuseTime <= 0)
    return false;
  auto now = time(nullptr);
  if (keyValidTime > 0 and generated + keyValidTime <= now)
    return true;
  if (sessionReuseTime > 0 and last + sessionReuseTime <= now)
    return true;
  return false;
}

bool MrpcSession::keyNeedsRefresh() const {
  return keyValidTime >= 10 and keyValid() <= keyValidTime * 2 / 10;
}

void MrpcEc::encrypt()
{
  if (not session)
    throw std::runtime_error("session missing");
  if (writer.cryptingLevel() == 0)
  {
    std::vector<u_char> iv;
    iv.resize(mobs::CryptBufAes::iv_size());
    mobs::CryptBufAes::getRand(iv);
    writer.startEncrypt(new mobs::CryptBufAes(session->sessionKey, iv, "", true));
  }
}

void MrpcEc::stopEncrypt()
{
  writer.stopEncrypt();
}

void MrpcEc::EncryptionFinished()
{
  LOG(LM_DEBUG, "Encryption finished " << level());
  encrypted = false;
  if (state == connectingServerConfirmed and level() == 2) {
    // hier muss die Verschlüsselung abgeschlossen werden, wenn der client ebenfalls die Verschlüsselung beendet hat;
    // ansonsten kommt der nächste Befehl im selben Crypt-Element
    LOG(LM_INFO, "connection established with wait");
    stopEncrypt();
    flush();
    state = connected;
  }
  //LOG(LM_INFO, "EF " << int(state) << " " << level());
  if (state == clientConfirmed)
    state = connected;
  else if (state == connected and level() == 2) {
    state = attachmentLength > 0 ? attachment : readyRead;
    LOG(LM_INFO, "EFS " << static_cast<int>(state));
  }
  // weiteres parsen anhalten
  stop();
}

void MrpcEc::Encrypt(const std::string &algorithm, const ObjectBase *keyInfo,
                    CryptBufBase *&cryptBufp)
{
  LOG(LM_DEBUG, "Encryption " << algorithm << " keyInfo " << keyInfo->to_string());
  if (not session)
    throw std::runtime_error("session missing");
  if (state == connectingServerConfirmed) {
    LOG(LM_INFO, "connection established without wait");
    //state = readyRead;
    state = connected;
  }
  if (keyInfo and keyInfo->isNull() and not session->sessionKey.empty()) {
    // TODO state, da nur für Server ??
    cryptBufp = new mobs::CryptBufAes(session->sessionKey);
    encrypted = true;
    session->last = time(nullptr);
    return;
  }

  auto ki = dynamic_cast<const mobs::KeyInfo *>(keyInfo);
  if (not ki)
    throw std::runtime_error("KeyInfo missing");
  std::string cipher = ki->CipherData.CipherValue();
  std::string keyName = ki->KeyName();

  std::vector<u_char> cip;

  LOG(LM_INFO, "AGREE " << ki->AgreementMethod.Algorithm() << " " << ki->AgreementMethod.KeyDerivationMethod.Algorithm());
  if (ki->AgreementMethod.Algorithm() == "http://www.w3.org/2009/xmlenc11#ECDH-ES" and
      ki->AgreementMethod.KeyDerivationMethod.Algorithm() == "http://www.w3.org/2021/04/xmldsig-more#hkdf") {
    //std::vector<u_char> salt;
    //std::vector<u_char> info;
    //size_t size = 32;
    mobs::from_string_base64(ki->AgreementMethod.OriginatorKeyInfo.KeyValue.ECKeyValue.PublicKey(), cip);
    LOG(LM_INFO, "KEY " << to_string_base64(cip));
    LOG(LM_INFO, "ALG " << ki->AgreementMethod.KeyDerivationMethod.HKDFParams.PRF.Algorithm());
    LOG(LM_INFO, "SAL " << ki->AgreementMethod.KeyDerivationMethod.HKDFParams.Salt());
    LOG(LM_INFO, "INF " << ki->AgreementMethod.KeyDerivationMethod.HKDFParams.Info());
    LOG(LM_INFO, "LEN " << ki->AgreementMethod.KeyDerivationMethod.HKDFParams.KeyLength());
  }

  if (algorithm == "aes-256-cbc") {
    try {
      loginReceived(cip, keyName);
    }
    catch (std::exception &e) {
      LOG(LM_ERROR, "login failed: " << e.what());
      session->sessionKey.clear();
    }
    if (session->sessionKey.empty()) {
      MrpcSessionReturnError eanswer;
      eanswer.error("login failed");
      xmlOut(eanswer);
      closeServer();
      resultObj = nullptr;
      throw std::runtime_error("login failed");
    }
    if (not session->generated)
      session->generated = time(nullptr);
    //LOG(LM_DEBUG, "New Session key retrieved " << mobs::to_string(session->sessionKey));
    cryptBufp = new mobs::CryptBufAes(session->sessionKey, keyName);
    encrypted = true;
  }
  session->last = time(nullptr);
}

void MrpcEc::filled(mobs::ObjectBase *obj, const std::string &error)
{
  LOG(LM_DEBUG, "filled " << obj->getObjectName() << ": " << obj->to_string(ConvObjToString().exportWoNull()) << (isEncrypted()? " OK":" UNENCRYPTED"));
  if (not error.empty())
    THROW("error in XML stream: " << error);
  session->last = time(nullptr);
  if (state == clientConfirmed)
    state = connected;
  if (auto err = dynamic_cast<MrpcSessionReturnError *>(obj)) {
    LOG(LM_ERROR, "Received MrpcSessionReturnError " << err->error());
    if (resultObj) {
      LOG(LM_WARNING, "overwrite result");
      resultObj = nullptr;
    }
    session->info = err->error();
    THROW("session error received: " << err->error());
  }
  else {
    if (resultObj)
      THROW("result object bereits vorhanden: " << resultObj->getObjectName());
    resultObj = std::unique_ptr<mobs::ObjectBase>(obj);
  }
  // parsen anhalten
  stop();
}

void MrpcEc::Attribute(const std::string &ns, const std::string &element, const std::string &attribut, const std::wstring &value) {
  LOG(LM_DEBUG, "Attribute " << element << "  " <<  attribut << " " << mobs::to_string(value));
  if (element == "MrpcAttachment" and attribut == "size") {
    std::streamsize s;
    try {
      s = std::stoi(value);
    } catch (...) {
      s = 0;
    }
    attachmentLength = s;
    LOG(LM_INFO, "Attachment follows " << s);
  }
}

std::streamsize MrpcEc::getAttachmentLength() const {
  return attachmentLength;
}

void MrpcEc::StartTag(const std::string &ns, const std::string &element)
{
  LOG(LM_DEBUG, "start " << element << " s " << static_cast<int>(state));
  // Wenn passendes Tag gefunden, dann Objekt einlesen
  if (element == "MrpcReset") { // Authentifizeirung zurücksetzen
    stop(); // parser anhalten wegen Statuswechsel
    state = fresh;
    if (session)
      session->clear();
    LOG(LM_INFO, "Server Reset");
  } else if (state == connectingServer or state == connectingClient or state == getPubKey) { // ohne Login nur fixe Auswahl
    if (element == "MrpcSessionLoginResult")
      fill(new MrpcSessionLoginResult);
    else if (element == "MrpcSessionAuth")
      fill(new MrpcSessionAuth);
    else if (element == "MrpcSessionReturnError")
      fill(new MrpcSessionReturnError);
    else if (element == "MrpcGetPublickey")
      fill(new MrpcGetPublickey);
    else if ((state != connectingServer or element != "methodCall") and (state != connectingClient or element != "methodResponse") and
             (state != getPubKey or element != "methodResponse")) {
      MrpcSessionReturnError eanswer;
      eanswer.error("login failed");
      xmlOut(eanswer);
      closeServer();
      THROW("unknown element " << element << " in initialization");
    }
  } else if (element == "MrpcSessionReturnError") {
    fill(new MrpcSessionReturnError);
  } else if (element == "MrpcNewEphemeralKey") {
    fill(new MrpcNewEphemeralKey);
  } else {
    auto o = ObjectBase::createObj(element);
    if (o)
      fill(o);
    else
      LOG(LM_WARNING, "unknown element " << element);
  }
}

void MrpcEc::EndTag(const std::string &ns, const std::string &element, bool emptyElement)
{
  LOG(LM_DEBUG, "end " << element << " lev " << level() << " encrypt=" << std::boolalpha << encrypted);
  // Element-Ende auf letzter verschlüsselter Ebene; hier kann das Objekt schon gelesen werden; bei Attachment aber weitermachen
  if (state == connected and not encrypted and level() == 2 and attachmentLength == 0)
    state = readyRead;
}

bool MrpcEc::inByteStreamAvail() {
  // es muss mindestens ein Zeichen im Buffer sein, für den Delimiter
  auto s = streambufI.getIstream().rdbuf()->in_avail();
  //LOG(LM_INFO, "IBSA " << s << " " << iStr.rdbuf()->in_avail());
  return s > 0 or iStr.rdbuf()->in_avail() > 0;
}

std::istream &MrpcEc::inByteStream(size_t sz)
{
  if (sz == 0)
    sz = getAttachmentLength();
  LOG(LM_DEBUG, "Mrpc::inByteStream " << mobs::CryptBufAes::aes_size(sz));
  if (not session)
    throw std::runtime_error("session missing");
  // schon jetzt alles wieder zurück
  state = connected;
  attachmentLength = 0;
  return byteStream(mobs::CryptBufAes::aes_size(sz), new mobs::CryptBufAes(session->sessionKey));
}

std::ostream &MrpcEc::outByteStream()
{
  std::vector<u_char> iv;
  iv.resize(mobs::CryptBufAes::iv_size());
  mobs::CryptBufAes::getRand(iv);
  if (not session)
    throw std::runtime_error("session missing");
  return writer.byteStream("\200", new mobs::CryptBufAes(session->sessionKey, iv, "", true));
}

std::streamsize MrpcEc::closeOutByteStream()
{
  auto s = writer.closeByteStream();
  if (checkAttachmentSize > 0 and s != checkAttachmentSize)
    THROW("byte size incorrect " << s << " written should be " << checkAttachmentSize);
  checkAttachmentSize = 0;
  return s;
}


MrpcEc::MrpcEc(std::istream &inStr, std::ostream &outStr, MrpcSession *mrpcSession, bool nonBlocking) :
    XmlReader(iStr), streambufI(inStr), streambufO(outStr),
    iStr(&streambufI), oStr(&streambufO),
    writer(oStr, mobs::XmlWriter::CS_utf8, false),
    session(mrpcSession)
{
  readTillEof(false);
  readNonBlocking(nonBlocking);
  oStr.exceptions(std::wostream::failbit | std::wostream::badbit);
  iStr.exceptions(std::wostream::failbit | std::wostream::badbit);
}




void MrpcEc::xmlOut(const ObjectBase &obj)
{
  XmlOut xo(&writer, mobs::ConvObjToString().exportXml().exportWoNull());
  obj.traverse(xo);
  //writer.putc('\n');
}

void MrpcEc::sendSingle(const ObjectBase &obj, std::streamsize attachmentSize)
{
  checkAttachmentSize = attachmentSize;
  encrypt();
  if (attachmentSize > 0) {
    writer.writeTagBegin(L"MrpcAttachment");
    writer.writeAttribute(L"size", std::to_wstring(attachmentSize));
    writer.writeTagEnd();
  }
  xmlOut(obj);
  stopEncrypt();
  flush();
}

void MrpcEc::closeServer()
{
  writer.writeTagEnd();
  flush();
  if (session)
    session->sessionId = 0; // nach dem Schließen des Servers ist die Session ungültig
}

void MrpcEc::flush()
{
  writer.sync();
}

// Server
bool MrpcEc::parseServer()
{
  LOG(LM_DEBUG, "parseServer " << static_cast<int>(state));
  if (level() <= 0 and state != fresh and state != closing) {
    writer.writeTagEnd();
    flush();
    state = closing;
    return true;
  }
  switch (state) {
    case fresh:
      // XML-Header
      writer.writeHead();
      //writer.writeTagBegin(L"methodCall");
      writer.writeTagBegin(L"methodResponse");
      state = connectingServer;
          __attribute__ ((fallthrough));
    case connectingServer:
      setMaxElementSize(4096);
      parse();
      LOG(LM_DEBUG, "pars done c " << std::boolalpha << static_cast<bool>(resultObj));
      if (auto *sess = dynamic_cast<MrpcSessionAuth *>(resultObj.get())) {
        session->info = STRSTR(sess->login() << '@' << sess->hostname() << '/' << sess->software());
        session->keyName = sess->keyId();
        LOG(LM_DEBUG, "MrpcSessionAuth received ID " << session->sessionId << " " << session->info);
        std::string pubKey = getSenderPublicKey(sess->keyId());
        if (sess->auth().empty() or
            pubKey.empty() or
            not digestVerify(session->sessionKey, sess->auth(), pubKey)) {
          LOG(LM_ERROR, "Auth failed");
          MrpcSessionReturnError eanswer;
          eanswer.error("auth failed");
          xmlOut(eanswer);
          flush();
          resultObj = nullptr;
          throw std::runtime_error("login failed");
        }
        LOG(LM_DEBUG, "Send MrpcSessionLoginResult");
        encrypt();
        MrpcSessionLoginResult answer;
        answer.sessId(session->sessionId);
        answer.sessionKeyValidTime(session->keyValidTime);
        answer.sessionReuseTime(session->sessionReuseTime);
        xmlOut(answer);
        // ist der State 'connectingServerConfirmed', dann wird der Ausgabestrom geflusht, wenn der Client ebenfalls
        // die Verschlüsselung flusht. (siehe isConnected() im client)
        // Ansonsten werden die Verschlüsselungen nicht unterbrochen
        state = connectingServerConfirmed;
        setMaxElementSize(256*1024*1024);
        // callback
        authenticated(sess->login(), sess->hostname(), sess->software());
      } else if (dynamic_cast<MrpcGetPublickey *>(resultObj.get())) {
        LOG(LM_INFO, "MrpcGetPublickey");
        MrpcGetPublickey answer;
        answer.pubkey(getServerPublicKey());
        if (not answer.pubkey().empty()) {
          xmlOut(answer);
          flush();
        } else {
          MrpcSessionReturnError eanswer;
          eanswer.error("getPubKey failed");
          xmlOut(eanswer);
          flush();
          resultObj = nullptr;
          throw std::runtime_error("getPubKey failed");
        }
      }
      resultObj = nullptr;
      break;
    case readyRead:
      state = connected;
      __attribute__ ((fallthrough));
    case connectingServerConfirmed:
    case connected:
      parse();
      LOG(LM_DEBUG, "pars done " << std::boolalpha << static_cast<bool>(resultObj));
      if (session->keyValidTime > 0 and session->generated + session->keyValidTime < time(nullptr)) {
        MrpcSessionReturnError eanswer;
        eanswer.error(STRSTR("KEY_EXPIRED"));
        stopEncrypt();
        xmlOut(eanswer); // Achtung: unverschlüsselt
        flush();
        throw std::runtime_error("reconnect: session key expired");
      }
      if (auto *ek = dynamic_cast<MrpcNewEphemeralKey *>(resultObj.get())) {
        keyChanged(ek->key(), session->keyName);
        resultObj = nullptr;
      }
      break;
    case closing:
      return false;
    case attachment:
      // Bytestream Modus
      //LOG(LM_INFO, "BLAH " << inByteStreamAvail());
      return inByteStreamAvail();
    case connectingClient:
    case clientConfirmed:
    case getPubKey:
      throw std::runtime_error("error while connecting");
  }
  return state == connected or state == readyRead or state == connectingServerConfirmed;
}


bool MrpcEc::parseClient()
{
  LOG(LM_DEBUG, "parseClient " << static_cast<int>(state));
  if (level() <= 0 and state != fresh and state != connectingClient and state != getPubKey) {
    session->sessionId = 0;
    THROW("Session ended");
  }
  if (state == attachment) { // Bytestream Modus
    //LOG(LM_INFO, "BLAH " << inByteStreamAvail());
    return inByteStreamAvail();
  }
  if (state != readyRead)
    parse();
  if (resultObj and state == connectingClient) {
    if (auto *sess = dynamic_cast<MrpcSessionLoginResult *>(resultObj.get())) {
      LOG(LM_DEBUG, "Session answer received " << sess->sessId());
      session->sessionId = sess->sessId();
      session->sessionReuseTime = sess->sessionReuseTime();
      session->keyValidTime = sess->sessionKeyValidTime();
      state = clientConfirmed;
      resultObj = nullptr;
    }
  }
  else if (resultObj and state == getPubKey) {
    if (auto *gp = dynamic_cast<MrpcGetPublickey *>(resultObj.get())) {
      LOG(LM_INFO, "GetPublickey answer received " << gp->pubkey());
      session->publicServerKey = gp->pubkey();
      state = fresh;
      resultObj = nullptr;
      return false;
    }
  }

  bool ret = state == readyRead;
  if (ret)
    state = connected;
  LOG(LM_DEBUG, "parseClient " << static_cast<int>(state) << " ret = " << std::boolalpha << ret);
  return ret;
}

void MrpcEc::clientRefreshKey(const std::string &serverKey) {
  if (not session)
    THROW("no session");
  if (state == fresh) { // ohne Connection einfach nur den Reconnect verhindern
    session->sessionKey.clear();
    return;
  }
  // neuen ephemeren Schlüssel generieren
  std::vector<u_char> secret;
  std::vector<u_char> eKey;
  ecdhGenerate(secret, eKey, serverKey);
  session->info = mobs::to_string_base64(eKey);
  session->generated = time(nullptr);
  // Verschlüsselung mit altem Schlüssel starten
  encrypt();
  // aus shared secret den session-key erzeugen
  hashHkdf(session->sessionKey, secret);
  MrpcNewEphemeralKey newKey;
  std::vector<u_char> v;
  from_string_base64(session->info, v);
  newKey.key(v);
  LOG(LM_INFO, "Sende MrpcNewEphemeralKey");
  xmlOut(newKey);
  // Verschlüsselung beenden, damit neuer Schlüssel wirksam wird
  stopEncrypt();
}

void MrpcEc::startSession(const std::string &keyId, const std::string &software, const std::string &privateKey,
                         const std::string &passphrase, const std::string &serverKey) {
  if (not session)
    THROW("no session");
  LOG(LM_DEBUG, "Start Session NewMode " << session->sessionId  << " reuse="
                                         << session->sessionReuseTime << " valid=" << session->keyValidTime);

  if (state == fresh and oStr.tellp() == 0) { // wenn schon Output, dann nicht initialisieren
    // XML-Header
    writer.writeHead();
    writer.writeTagBegin(L"methodCall");
  }
  std::vector<u_char> eKey;
  if (state == fresh and not session->info.empty() and session->keyValid() > 0) {
    LOG(LM_DEBUG, "Reuse key unconnected");
    mobs::from_string_base64(session->info, eKey);
  } else {
    // ephemeren Schlüssel generieren und SessionKey nach HKDF erzeugen
    std::vector<u_char> secret;
    ecdhGenerate(secret, eKey, serverKey);
    session->info = mobs::to_string_base64(eKey);
    // aus shared secret den session-key erzeugen
    hashHkdf(session->sessionKey, secret);
    session->generated = time(nullptr);
    if (state == fresh) {
      session->keyName = keyId;
      session->sessionReuseTime = 0;
      session->keyValidTime = 0;
    }
  }
  std::vector<u_char> iv;
  iv.resize(mobs::CryptBufAes::iv_size());
  mobs::CryptBufAes::getRand(iv);
  mobs::KeyInfo keyInfo; // Key und Agreement in KeyInfo einpacken
  keyInfo.AgreementMethod.Algorithm("http://www.w3.org/2009/xmlenc11#ECDH-ES");
  keyInfo.AgreementMethod.KeyDerivationMethod.Algorithm("http://www.w3.org/2021/04/xmldsig-more#hkdf");
#if 1
  keyInfo.AgreementMethod.KeyDerivationMethod.HKDFParams.PRF.Algorithm("http://www.w3.org/2001/04/xmlenc#sha256");
  keyInfo.AgreementMethod.KeyDerivationMethod.HKDFParams.KeyLength(32);
#endif
  mobs::setEcKeyInfo(keyInfo.AgreementMethod.OriginatorKeyInfo.KeyValue, mobs::getPublicKey(eKey));
  //mobs::setEcKeyInfo(keyInfo.AgreementMethod.RecipientKeyInfo.KeyValue, serverKey);
  //keyInfo.AgreementMethod.RecipientKeyInfo.KeyName("server");
  writer.startEncrypt((new mobs::CryptBufAes(session->sessionKey, iv, "", true))/*->setRecipientKeyBase64(session->info)*/, &keyInfo);
  //LOG(LM_INFO, "KEYINFO " << keyInfo.to_string(mobs::ConvObjToString().exportXmlWithNS().exportWoNull().doIndent()));

  LOG(LM_DEBUG, "New Session startet, cipher " << session->info);

  if (state != fresh) // MrpcSessionAuth nur beim Öffnen der Connection senden
    return;
  state = connectingClient;

  MrpcSessionAuth loginData;
  loginData.software(software);
  loginData.hostname(getNodeName());
  loginData.login(getLoginName());
  loginData.keyId(keyId);
  // Zu Bestätigung der Authentizität den Session-Key signieren
  std::vector<u_char> auth;
  digestSign(session->sessionKey, auth, privateKey, passphrase);
  loginData.auth(auth);
  LOG(LM_DEBUG, "Send MrpcSessionAuth");
  xmlOut(loginData);
}

void MrpcEc::getPublicKey() {
  if (not session)
    THROW("no session");
  LOG(LM_DEBUG, "getPublicKey");

  if (state == fresh and oStr.tellp() == 0) { // wenn schon Output, dann nicht initialisieren
    // XML-Header
    writer.writeHead();
    writer.writeTagBegin(L"methodCall");
  }
  MrpcGetPublickey obj;
  xmlOut(obj);
  flush();
  state = getPubKey;
}

void MrpcEc::setEcdhSessionKey(const std::vector<u_char> &cipher, const std::string &privateKey, const std::string &passwd) const {
  if (not session)
    throw std::runtime_error("session missing");
  if (not session->sessionKey.empty()) {
    LOG(LM_DEBUG, "Refresh Key");
    session->generated = 0;
    session->sessionKey.clear();
  }
  // keyId leer, der Sender ist hier noch nicht bekannt; SessionAuth erfolgt später
  // pub-key vom DER ins PEM-Format bringen
  std::string ephemeralKey = mobs::getPublicKey(cipher);
  LOG(LM_DEBUG, "Ephemeral Key " << ephemeralKey);
  std::vector<u_char> secret;
  // aus ephemeral key das shared secret ermitteln
  deriveSharedSecret(secret, ephemeralKey, privateKey, passwd);
  // aus shared secret den session-key erzeugen
  hashHkdf(session->sessionKey, secret);
  session->last = time(nullptr);
  if (not session->generated)
    session->generated = session->last;
}


bool MrpcEc::isConnected() const
{
  return state == connected or state == readyRead or state == connectingServerConfirmed or state == clientConfirmed or state == attachment;
}


bool MrpcEc::serverKeepSession() const
{
  return session and session->sessionReuseTime > 0;
}


} // mobs