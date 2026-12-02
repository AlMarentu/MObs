// Bibliothek zur einfachen Verwendung serialisierbarer C++-Objekte
// für Datenspeicherung und Transport
//
// Copyright 2025 Matthias Lautner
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


#include "objtypes.h"
#include "aes.h"
#include "logging.h"

#include <openssl/ssl.h>
#include <openssl/rand.h>
#include <openssl/evp.h>
#include <openssl/err.h>
#include <vector>
#include <array>
#include <iomanip>
#include <algorithm>

#ifdef STREAMLOG
#define CSBLOG(x, y) LOG(x, y)
#else
#define CSBLOG(x, y)
#endif

// >= iv_size && >= key_size
#define KEYBUFLEN 32
#define INPUT_BUFFER_LEN 8192

namespace mobs_internal {
std::string openSslGetError();
}

namespace {


class openssl_exception : public std::runtime_error {
public:
  explicit openssl_exception(const std::string &log = "") : std::runtime_error(log + " " + mobs_internal::openSslGetError()) {
    CSBLOG(LM_DEBUG, "openssl: " << what());
  }
};

}


class mobs::CryptBufAesData { // NOLINT(cppcoreguidelines-pro-type-member-init)
public:
  ~CryptBufAesData()
  {
    if (ctx)
      EVP_CIPHER_CTX_free(ctx);
    if (mdctx)
      EVP_MD_CTX_free(mdctx);
  }
  void initAES()
  {
    // This initially zeros out the Key and IV, and then uses the EVP_BytesToKey to populate these two data structures.
    // In this case we are using Sha1 as the key-derivation function and the same password used when we encrypted the
    // plaintext. We use a single iteration (the 6th parameter).
//    key.fill(0);
//    iv.fill(0);
    if (not EVP_BytesToKey(EVP_aes_256_cbc(), EVP_sha1(), salt.data(), (u_char*)passwd.c_str(), int(passwd.length()), 1, key.data(), iv.data()))
      throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
  }

  void newSalt()
  {
    int r = RAND_bytes(salt.data(), int(salt.size()));
    if (r < 0)
      throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
  }

  void md_init() {
    if (not md_algo.empty()) {
      md = EVP_get_digestbyname(md_algo.c_str());
      if (not md)
        THROW("hash algorithm " << md_algo << " not available");
      mdctx = EVP_MD_CTX_new();
      EVP_DigestInit_ex(mdctx, md, nullptr);
    }
  }

  std::array<mobs::CryptBufAes::char_type, INPUT_BUFFER_LEN + EVP_MAX_BLOCK_LENGTH> buffer;
  std::array<u_char, INPUT_BUFFER_LEN + EVP_MAX_BLOCK_LENGTH> inputBuf; // NOLINT(cppcoreguidelines-pro-type-member-init)
  u_char *inputStart = inputBuf.data();
  std::array<u_char, 8> salt{};
  std::array<u_char, KEYBUFLEN> iv{};
  std::array<u_char, KEYBUFLEN> key{};
  std::vector<u_char> md_value{}; // hash-wert
  EVP_CIPHER_CTX *ctx = nullptr;
  EVP_MD_CTX *mdctx = nullptr; // hash context
  const EVP_MD *md = nullptr; // hash algo
  std::string md_algo;
  std::string passwd;
  std::string id;
  std::string rcptKey;
  CryptBufAes::pos_type inPos = 0;
  CryptBufAes::pos_type outPos = 0;
  bool initIV = false;  // iv aus stream lesen
  bool salted = false;  // iv aus salt generieren und schreiben
  bool finished = false;
};

const std::vector<u_char> &mobs::CryptBufAes::hash() const {
  return data->md_value;
}

std::string mobs::CryptBufAes::hashStr() const {
  std::stringstream x;
  for (auto c:data->md_value)
    x << std::hex << std::setfill('0') << std::setw(2) << u_int(c);
  return x.str();
}

void mobs::CryptBufAes::hashAlgorithm(const std::string &algo) {
  data->md_algo = algo;
}

void mobs::CryptBufAes::getRand(std::vector<u_char> &rand) {
  int r = RAND_bytes(rand.data(), int(rand.size()));
  if (r < 0)
    throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
}


mobs::CryptBufAes::CryptBufAes(const std::string &pass, const std::string &id) : CryptBufBase() {
  TRACE("");
  data = std::unique_ptr<CryptBufAesData>(new mobs::CryptBufAesData);
  data->passwd = pass;
  data->id = id;
  data->salted = true;
}

mobs::CryptBufAes::CryptBufAes(const std::vector<u_char> &key, const std::vector<u_char> &iv, const std::string &id, bool writeIV) {
  TRACE("");
  data = std::unique_ptr<CryptBufAesData>(new mobs::CryptBufAesData);
  data->id = id;
  data->initIV = writeIV;
  std::copy_n(key.data(), std::min(key.size(), sizeof(data->key)), data->key.data());
  std::copy_n(iv.data(),  std::min(iv.size(), sizeof(data->iv)), data->iv.data());
}

mobs::CryptBufAes::CryptBufAes(const std::vector<u_char> &key, const std::string &id) {
  TRACE("");
  data = std::unique_ptr<CryptBufAesData>(new mobs::CryptBufAesData);
  data->id = id;
  data->initIV = true;
  std::copy_n(key.data(), std::min(key.size(), sizeof(data->key)), data->key.data());
}

mobs::CryptBufAes::~CryptBufAes() {
  TRACE("");
}


std::streamsize mobs::CryptBufAes::showmanyc() {
  if (data->finished)
    return -1;
  std::streamsize s = canRead();
  if (s == 0)
    return 0;
  auto sz = underflowWorker(true);
  if (sz == 0)
    return data->finished ? -1 : 0;
  return sz;
}

/*
int mobs::CryptBufAes::sync() {
  TRACE("");
  LOG(LM_INFO, "CryptBufAes::sync");
  CryptBufBase::sync();
  //finalize();
  return isGood() ? 0 : -1;
}
*/


mobs::CryptBufAes::int_type mobs::CryptBufAes::underflow() {
  TRACE("");
//  std::cout << "underflow3 " << "\n";
  try {
    if (data->finished)
      return Traits::eof();
    int len = underflowWorker(false);
 //    std::cout << "GC2 = " << len << " ";
    if (len)
      return Traits::to_int_type(*Base::gptr());
    if (data->ctx)
      throw std::runtime_error("Keine Daten obwohl Quelle nicht leer");
  } catch (std::exception &e) {
    LOG(LM_ERROR, "Exception " << e.what());
    if (data->ctx) {
      EVP_CIPHER_CTX_free(data->ctx);
      data->ctx = nullptr;
    }
    setBad();
    throw std::ios_base::failure(e.what(), std::io_errc::stream);
  }
  return Traits::eof();
}

int mobs::CryptBufAes::underflowWorker(bool nowait) {
  int len;
  std::streamsize sz = std::distance(data->inputBuf.data(), data->inputStart);
  do
  {
    auto maxFree = static_cast<std::streamsize>(data->inputBuf.size()) - EVP_MAX_BLOCK_LENGTH - sz;
    std::streamsize s = nowait ? canRead() : maxFree;
    if (s < 0 or s > maxFree)
      s = maxFree;
    if (nowait and s <= 0)
      break;
    std::streamsize n = doRead(reinterpret_cast<char *>(data->inputStart), s);
    if (n == 0) {
      data->finished = true;
      break;
    }
    data->inputStart += n;
    sz += n;
  } while (sz < static_cast<std::streamsize>(data->inputBuf.size()) / 2); // Buffer wenigstens halb voll kriegen
  {
    u_char *start = data->inputBuf.data();
    if (not data->ctx) {
//        LOG(LM_INFO, "AES init");
      if (data->initIV) {
        auto is = static_cast<std::streamsize>(iv_size());
        if (sz < is) {
          if (nowait)
            return 0;
          THROW("data missing");
        }
        std::copy_n(start, is, data->iv.data());
        start += is;
        sz -= is;
      } else if (data->salted and sz >= 16 and std::string((char *) data->inputBuf.data(), 8) == "Salted__") {
        std::copy_n(start + 8, 8, data->salt.data());
        start += 16;
        sz -= 16;
        data->initAES();
      }
      else if (nowait and data->salted and sz < 16)
        return 0;

      if (not ((data->ctx = EVP_CIPHER_CTX_new())))
        throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
      if (1 != EVP_DecryptInit_ex(data->ctx, EVP_aes_256_cbc(), nullptr, data->key.data(), data->iv.data()))
        throw openssl_exception(LOGSTR(""));
      data->md_init();
      data->initIV = false;
    }
    data->inputStart = data->inputBuf.data();
    if (1 != EVP_DecryptUpdate(data->ctx, (u_char *) data->buffer.data(), &len, start, int(sz)))
      throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
  }
  if (data->finished) {
    int lenf;
    if (1 != EVP_DecryptFinal_ex(data->ctx, (u_char *) &data->buffer[len], &lenf))
      throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
    len += lenf;
    //    EVP_CIPHER_CTX_reset(data->ctx);
    EVP_CIPHER_CTX_free(data->ctx);
//      LOG(LM_INFO, "AES done");
    data->ctx = nullptr;
  }
  if (data->mdctx) {
    EVP_DigestUpdate(data->mdctx, data->buffer.data(), len);
    if (data->finished) {
      data->md_value.resize(EVP_MAX_MD_SIZE);
      u_int md_len;
      EVP_DigestFinal_ex(data->mdctx, data->md_value.data(), &md_len);
      data->md_value.resize(md_len);
    }
  }
  Base::setg(data->buffer.data(), data->buffer.data(), data->buffer.data() + len);
  data->inPos += len;
  return len;
}

void mobs::CryptBufAes::ctxInit() {
  if (not data->ctx) {
    if (data->salted) {
      CSBLOG(LM_DEBUG, "AES init");
      openSalt();
      data->initAES();
    }
    if (not ((data->ctx = EVP_CIPHER_CTX_new())))
      throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
    if (1 != EVP_EncryptInit_ex(data->ctx, EVP_aes_256_cbc(), nullptr, data->key.data(), data->iv.data()))
      throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
    data->md_init();
  }
}

mobs::CryptBufAes::int_type mobs::CryptBufAes::overflow(mobs::CryptBufAes::int_type ch) {
  TRACE("");
//  std::cout << "overflow3 " << int(ch) << "\n";
  try {
    ctxInit();

    if (Base::pbase() != Base::pptr()) {
      int len;
      std::array<u_char, INPUT_BUFFER_LEN + EVP_MAX_BLOCK_LENGTH> buf; // NOLINT(cppcoreguidelines-pro-type-member-init)
      int ofs = 0;
      if (data->initIV) {
        data->initIV = false;
        ofs = int(iv_size());
        std::copy_n(data->iv.data(), ofs, buf.data());
      }
      if (data->mdctx)
        EVP_DigestUpdate(data->mdctx, (u_char *) Base::pbase(), std::distance(Base::pbase(), Base::pptr()));
      data->outPos += std::distance(Base::pbase(), Base::pptr());
      //std::cerr << "\nDDD " << std::string((char *)Base::pbase(), std::distance(Base::pbase(), Base::pptr())) << std::endl;


//    size_t  s = std::distance(Base::pbase(), Base::pptr());
//    char *cp =  (Base::pbase());
      if (1 != EVP_EncryptUpdate(data->ctx, &buf[ofs], &len, (u_char *) (Base::pbase()),
                                 int(std::distance(Base::pbase(), Base::pptr()))))
        throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
//    CSBLOG(LM_DEBUG, "Writing " << len << "  was " << std::distance(Base::pbase(), Base::pptr()));
      len += ofs;
      doWrite((char *) (buf.data()), len);
//      std::cout << "overflow2 schreibe " << std::distance(Base::pbase(), Base::pptr()) << "\n";

      CryptBufBase::setp(data->buffer.begin(), data->buffer.end()); // buffer zurücksetzen
    }
    if (not Traits::eq_int_type(ch, Traits::eof()))
      Base::sputc(Traits ::to_char_type(ch));
    if (isGood())
      return ch;
  } catch (std::exception &e) {
    LOG(LM_ERROR, "Exception " << e.what());
    setBad();
    throw std::ios_base::failure(e.what(), std::io_errc::stream);
  }
  return Traits::eof();
}

void mobs::CryptBufAes::finalize() {
  TRACE("");
  // bei leerer Eingabe, hier Verschlüsselung beginnen
  ctxInit();
  if (data->initIV) {
    data->initIV = false;
    doWrite((char *)(data->iv.data()), iv_size());
  }
  pubsync();
  if (data->ctx) {
    std::array<u_char, EVP_MAX_BLOCK_LENGTH> buf; // NOLINT(cppcoreguidelines-pro-type-member-init)
    int len;
    if (1 != EVP_EncryptFinal_ex(data->ctx, buf.data(), &len))
      throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
//    EVP_CIPHER_CTX_reset(data->ctx);
    EVP_CIPHER_CTX_free(data->ctx);
    data->ctx = nullptr;
    //CSBLOG(LM_DEBUG, "Writing. " << len);
    doWrite(reinterpret_cast<char *>(buf.data()), len);
    if (data->mdctx) {
      data->md_value.resize(EVP_MAX_MD_SIZE);
      u_int md_len;
      EVP_DigestFinal_ex(data->mdctx, data->md_value.data(), &md_len);
      data->md_value.resize(md_len);
    }
  }
  CryptBufBase::finalize();
}

void mobs::CryptBufAes::openSalt() {
  TRACE("");
  data->newSalt();
  doWrite("Salted__", 8);
  doWrite(reinterpret_cast<char *>(data->salt.data()), data->salt.size());
  //CSBLOG(LM_DEBUG, "Writing salt " << 8 + data->salt.size());
}

std::string mobs::CryptBufAes::getRecipientId(size_t pos) const {
  return data->id;
}

size_t mobs::CryptBufAes::iv_size() {
  int i = EVP_CIPHER_iv_length(EVP_aes_256_cbc());
  if (i < 0)
    throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
  return size_t(i);
}

size_t mobs::CryptBufAes::key_size() {
  int i = EVP_CIPHER_key_length(EVP_aes_256_cbc());
  if (i < 0)
    throw openssl_exception(LOGSTR("mobs::CryptBufAes"));
  return size_t(i);
}

// für ausschließlich tellp/g verwenden
mobs::CryptBufAes::pos_type mobs::CryptBufAes::seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode which) {
  //LOG(LM_INFO, "CryptBufAes::seekoff " << off << " " << dir << " " << which);
  if (dir != std::ios_base::cur or off != 0)
    return {off_type(-1)};
  if (which & std::ios_base::out)
    return pos_type(data->outPos - static_cast<off_type>(std::distance(Base::pbase(), Base::pptr())));
  if (which & std::ios_base::in)
    return pos_type(data->inPos - static_cast<off_type>(std::distance(Base::gptr(), Base::egptr())));
  return pos_type(off_type(-1));
}

std::string mobs::CryptBufAes::getRecipientKeyBase64(size_t pos) const {
  if (pos == 0)
    return data->rcptKey;
  return CryptBufBase::getRecipientKeyBase64(pos);
}

mobs::CryptBufAes *mobs::CryptBufAes::setRecipientKeyBase64(const std::string &b64) {
  data->rcptKey = b64;
  return this;
}


std::string mobs::to_aes_string(const std::string &s, const std::string &pass) {
  TRACE("");
  std::stringstream ss;

  mobs::CryptOstrBuf streambuf(ss, new mobs::CryptBufAes(pass));
  std::wostream xStrOut(&streambuf);
  xStrOut << mobs::CryptBufAes::base64(true);
  xStrOut << mobs::to_wstring(s);
  streambuf.finalize();

  return ss.str();
}

std::string mobs::from_aes_string(const std::string &s, const std::string &pass) {
  TRACE("");
  std::stringstream ss(s);
  mobs::CryptIstrBuf streambuf(ss, new mobs::CryptBufAes(pass));
  std::wistream xStrIn(&streambuf);
  xStrIn.exceptions(std::ios::badbit);
  streambuf.getCbb()->setBase64(true);
  std::string res;
  wchar_t c;
  while (not xStrIn.get(c).eof())
    res += u_char(c);
  return res;
}




