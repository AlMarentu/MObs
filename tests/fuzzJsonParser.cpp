//
// Created by Matthias Lautner on 12.11.26.
//

#include <cstdint>
#include <cstddef>


#include "jsonparser.h"
#include "xmlparser.h"
#include <sstream>
#include "xmlread.h"

using namespace std;


namespace {
    class JParser : public mobs::JsonParser {
    public:
        explicit JParser(const string &i) : mobs::JsonParser(i) {};

        void Key(const std::string &value) override {  };

        void Value(const std::string &value, bool charType) override { };

        void StartArray() override {  }

        void EndArray() override {  }

        void StartObject() override {  }

        void EndObject() override {  }

        string lastValue;
    };
}



// Einstiegspunkt für libFuzzer
extern "C" int LLVMFuzzerTestOneInput(const char *data, size_t size) {
    try {
        string input(data, size);
        JParser parser(input);
        parser.parse();
    } catch (exception &e) { }
    return 0;
}