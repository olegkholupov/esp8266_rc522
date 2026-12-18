#include "rfid.hpp"
#include <string>

int main() {
    rfid::Reader blank("sim://blank-ultralight");
    blank.scan();
    blank.type2Info(true);
    blank.formatNdef(true);
    rfid::Reader tag("sim://ntag216");
    tag.scan();
    tag.type2Info();
    const auto original=tag.readNdef().raw;
    tag.writeNdefText("sdk-test-01");
    if (tag.readNdef().raw.size()!=18) return 1;
    tag.writeNdefUri("https://example.org/");
    if (tag.readNdef().records.at(0).kind!=RFID_NDEF_URI) return 2;
    tag.writeNdef(original);
    return tag.readNdef().raw!=original;
}
