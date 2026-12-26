#include <scripthook.h>

Resource
{
        engine::log("cpptest started as", engine::getCurrentResourceName());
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
        engine::setInterval(5000, [] {
                engine::Result pong = engine::callExport("bloodtest", "ping");
                engine::log("bloodtest's ping export answered", pong.ok ? pong.value.asText() : pong.error);
        });
}
