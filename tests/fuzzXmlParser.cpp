//
// Created by Matthias Lautner on 12.11.26.
//

#include <cstdint>
#include <cstddef>


#include "xmlparser.h"
#include <sstream>

#include "logging.h"
#include "xmlread.h"

using namespace std;


namespace {
   class XParserW : public mobs::XmlParserW {
public:
  explicit XParserW(const wstring &i) : mobs::XmlParserW(str), str(i) { attributAfterStart(false); }

  void Attribute(const string &ns, const std::string &element, const std::string &attribut, const std::wstring &value, bool nsOk) override { }

  void Value(const std::wstring &value) override {  }

  void Base64(const std::vector<u_char> &base64) override {  }

  void StartTag(const string &ns, const std::string &element, bool nsOk) override {  }

  void EndTag(const string &ns, const std::string &element, bool emptyElement, bool noAttributes) override {  }

  void ProcessingInstruction(const std::string &element, const std::string &attribut,
                             const std::wstring &value) override {  }


  std::wistringstream str;
};

class XParserReader : public mobs::XmlReader {
public:
  explicit XParserReader(const wstring &i) : XmlReader(str), str(i) {}

  void Attribute(const string &ns, const std::string &element, const std::string &attribut, const std::wstring &value) override { }

  void Value(const std::wstring &value) override {  }

  void Base64(const std::vector<u_char> &base64) override {  }

  void StartTag(const string &ns, const std::string &element) override {   }

  void EndTag(const string &ns, const std::string &element, bool emptyElement) override { }

  void Encrypt(const std::string &algorithm, const mobs::ObjectBase *keyInfo, mobs::CryptBufBase *&cryptBufp) override {  }

  void filled(mobs::ObjectBase *obj, const std::string &error) override {  }

  void EncryptionFinished() override { }


  std::wistringstream str;
};


}



// Einstiegspunkt für libFuzzer
extern "C" int LLVMFuzzerTestOneInput(const wchar_t *data, size_t size) {
    try {
        logging::currentLevel = logging::lm_none;
        wstring input(data, size / 4);
        //XParserW parser(input);
        XParserReader parser(input);
        parser.parse();
    } catch (exception &e) { }
    return 0;
}