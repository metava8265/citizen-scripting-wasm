#include <scripthook.h>

Resource
{
        engine::log("cpptest started as", engine::getCurrentResourceName());
        engine::log("version", engine::getResourceMetadata("", "version").value_or("none"), "author", engine::getResourceMetadata("", "author").value_or("none"), "bloodtest version", engine::getResourceMetadata("bloodtest", "version").value_or("none"), "missing", engine::getResourceMetadata("", "missing").value_or("none"));
        engine::log("joaat adder", engine::joaat("adder"), "GET_HASH_KEY adder", (uint32_t)MISC::GET_HASH_KEY("adder"));
        engine::onKeyDown([](int vk) {
                if (vk == 0x74) {
                        engine::log("cpptest saw F5");
                }
        });
        engine::onStop([] {
                engine::log("cpptest stopped");
        });
        engine::addExport("position", [] {
                return ENTITY::GET_ENTITY_COORDS(PLAYER::PLAYER_PED_ID(), 1);
        });
        engine::on("greet", [](std::string who) {
                engine::log("greeted by", who, "from", engine::getInvokingResource());
        });
        engine::on("fromDotnet", [](Vector3 at, Entity who, int number, std::string text) {
                engine::log("dotnettest sent", at, who, number, text);
        });
        engine::setInterval(5000, [] {
                engine::Result hello = engine::callExport("dotnettest", "hello", "cpptest");
                engine::log("dotnettest's hello export answered", hello.ok ? hello.value.asText() : hello.error);
                engine::log("this script hash", (uint32_t)SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME(), "shared is", engine::joaat("shared"), "thread", SCRIPT::GET_ID_OF_THIS_THREAD());
                engine::Result pong = engine::callExport("bloodtest", "ping");
                engine::log("bloodtest's ping export answered", pong.ok ? pong.value.asText() : pong.error);
        });
}
