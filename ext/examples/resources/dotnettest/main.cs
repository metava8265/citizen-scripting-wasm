using System.Runtime.InteropServices;

public static class Resource {
        public static void Start()
        {
                Engine.Log("dotnettest started as", Engine.GetCurrentResourceName(), "version", Engine.GetResourceMetadata("", "version") ?? "none", "on", RuntimeInformation.FrameworkDescription);
                Engine.Log("joaat adder", Engine.Joaat("adder"));
                Engine.AddExport("hello", (string who) => "hello " + who + ", from .NET");
                Engine.On("greet", (string who) => Engine.Log("greeted by", who, "from", Engine.GetInvokingResource()));
                Engine.OnKeyDown(key => {
                        if (key == 0x78) {
                                Engine.Log("F9 went down");
                                throw new System.InvalidOperationException("dotnettest threw on purpose");
                        }
                });
                Engine.OnStop(() => Engine.Log("dotnettest stopped"));
                Engine.SetInterval(5000, () => {
                        Entity me = PLAYER.PLAYER_PED_ID();
                        Vector3 at = ENTITY.GET_ENTITY_COORDS(me, 1);
                        Engine.Log("player", me, "is at", at, "on thread", SCRIPT.GET_ID_OF_THIS_THREAD(), "shared global 0", Engine.GetGlobal<int>("shared", 0)?.ToString() ?? "unreadable");
                        Result pong = Engine.CallExport("bloodtest", "ping");
                        Engine.Log("bloodtest's ping export answered", pong.Ok ? pong.Value : pong.Error);
                        Engine.Emit("fromDotnet", at, me, 42, "text");
                });
        }
}
