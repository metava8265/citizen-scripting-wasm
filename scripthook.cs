global using Any = System.UInt64;

using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;

public struct Entity : IEquatable<Entity> {
        public ulong Low;
        public ulong High;

        public Entity(ulong low, ulong high)
        {
                Low = low;
                High = high;
        }

        public bool Exists => Low != 0 || High != 0;
        public bool Equals(Entity other) => Low == other.Low && High == other.High;
        public override bool Equals(object other) => other is Entity entity && Equals(entity);
        public override int GetHashCode() => HashCode.Combine(Low, High);
        public static bool operator ==(Entity a, Entity b) => a.Equals(b);
        public static bool operator !=(Entity a, Entity b) => !a.Equals(b);
        public static implicit operator bool(Entity entity) => entity.Exists;
        public override string ToString() => High.ToString("x16") + Low.ToString("x16");
}

public struct Vector3 {
        public float X;
        public float Y;
        public float Z;

        public Vector3(float x, float y, float z)
        {
                X = x;
                Y = y;
                Z = z;
        }

        public override string ToString() => Engine.Text(X) + " " + Engine.Text(Y) + " " + Engine.Text(Z);
}

public sealed class Result {
        public bool Ok;
        public object Value;
        public string Error;
}

internal static unsafe class EngineHost {
        [DllImport("engine", EntryPoint = "log")]
        [WasmImportLinkage]
        public static extern void Log(int level, byte* text, uint size);

        [DllImport("engine", EntryPoint = "now")]
        [WasmImportLinkage]
        public static extern long Now();

        [DllImport("engine", EntryPoint = "native")]
        [WasmImportLinkage]
        public static extern int Native(ulong hash, ulong* args, uint count, uint outs, ulong* results, uint room);

        [DllImport("engine", EntryPoint = "native_text")]
        [WasmImportLinkage]
        public static extern void NativeText(uint index, byte* text, uint size);

        [DllImport("engine", EntryPoint = "notify")]
        [WasmImportLinkage]
        public static extern void Notify(byte* text, uint size);

        [DllImport("engine", EntryPoint = "emit")]
        [WasmImportLinkage]
        public static extern int Emit(byte* to, uint toSize, byte* name, uint nameSize, byte* data, uint dataSize);

        [DllImport("engine", EntryPoint = "next_event")]
        [WasmImportLinkage]
        public static extern int NextEvent(byte* output, uint room);

        [DllImport("engine", EntryPoint = "export_call")]
        [WasmImportLinkage]
        public static extern int ExportCall(byte* resource, uint resourceSize, byte* name, uint nameSize, byte* data, uint dataSize);

        [DllImport("engine", EntryPoint = "export_args")]
        [WasmImportLinkage]
        public static extern int ExportArgs(byte* output, uint room);

        [DllImport("engine", EntryPoint = "export_return")]
        [WasmImportLinkage]
        public static extern void ExportReturn(int ok, byte* data, uint size);

        [DllImport("engine", EntryPoint = "export_result")]
        [WasmImportLinkage]
        public static extern int ExportResult(byte* output, uint room);

        [DllImport("engine", EntryPoint = "keys")]
        [WasmImportLinkage]
        public static extern int Keys(byte* output, uint room);

        [DllImport("engine", EntryPoint = "resource_name")]
        [WasmImportLinkage]
        public static extern int ResourceName(byte* output, uint room);

        [DllImport("engine", EntryPoint = "metadata")]
        [WasmImportLinkage]
        public static extern int Metadata(byte* resource, uint resourceSize, byte* key, uint keySize, byte* output, uint room);

        [DllImport("engine", EntryPoint = "global")]
        [WasmImportLinkage]
        public static extern int Global(uint hash, uint offset, uint width, void* data, int write);
}

public unsafe struct NativeCall {
        private fixed ulong args[32];
        private fixed ulong results[68];
        private uint count;
        private uint outs;
        private uint outCount;

        public void Put(int value)
        {
                args[count++] = (uint)value;
        }

        public void Put(bool value)
        {
                args[count++] = value ? 1ul : 0ul;
        }

        public void Put(float value)
        {
                args[count++] = BitConverter.SingleToUInt32Bits(value);
        }

        public void Put(Entity value)
        {
                args[count++] = value.Low;
                args[count++] = value.High;
        }

        public void Put(Vector3 value)
        {
                args[count++] = BitConverter.SingleToUInt32Bits(value.X) | (ulong)BitConverter.SingleToUInt32Bits(value.Y) << 32;
                args[count++] = BitConverter.SingleToUInt32Bits(value.Z);
        }

        public void Put(string value)
        {
                byte[] bytes = Encoding.UTF8.GetBytes(value ?? "");
                fixed (byte* at = bytes) {
                        EngineHost.NativeText(count, at, (uint)bytes.Length);
                }
                args[count++] = 0;
        }

        public void Out(ulong initial)
        {
                outs |= 1u << (int)count;
                outCount++;
                args[count++] = initial;
        }

        public void Out(int initial)
        {
                Out((ulong)(uint)initial);
        }

        public void Out(float initial)
        {
                Out((ulong)BitConverter.SingleToUInt32Bits(initial));
        }

        public void Out(bool initial)
        {
                Out(0ul);
        }

        public void Out(Vector3 initial)
        {
                Out(0ul);
        }

        public void Out(Entity initial)
        {
                Out(0ul);
        }

        private void Invoke(ulong hash)
        {
                fixed (ulong* given = args) {
                        fixed (ulong* taken = results) {
                                EngineHost.Native(hash, given, count, outs, taken, 4 + 2 * outCount);
                        }
                }
        }

        public void Run(ulong hash)
        {
                Invoke(hash);
        }

        public int RunInt(ulong hash)
        {
                Invoke(hash);
                return (int)(uint)results[0];
        }

        public bool RunBool(ulong hash)
        {
                Invoke(hash);
                return (byte)results[0] != 0;
        }

        public float RunFloat(ulong hash)
        {
                Invoke(hash);
                return BitConverter.UInt32BitsToSingle((uint)results[0]);
        }

        public Entity RunEntity(ulong hash)
        {
                Invoke(hash);
                return new Entity(results[0], results[1]);
        }

        public Vector3 RunVector(ulong hash)
        {
                Invoke(hash);
                return new Vector3(BitConverter.UInt32BitsToSingle((uint)results[0]), BitConverter.UInt32BitsToSingle((uint)(results[0] >> 32)), BitConverter.UInt32BitsToSingle((uint)results[1]));
        }

        public ulong TookAny(int slot) => results[4 + 2 * slot];

        public int TookInt(int slot) => (int)(uint)results[4 + 2 * slot];

        public float TookFloat(int slot) => BitConverter.UInt32BitsToSingle((uint)results[4 + 2 * slot]);

        public bool TookBool(int slot) => (uint)results[4 + 2 * slot] != 0;

        public Entity TookEntity(int slot) => new Entity(results[4 + 2 * slot], results[5 + 2 * slot]);

        public Vector3 TookVector(int slot) => new Vector3(BitConverter.UInt32BitsToSingle((uint)results[4 + 2 * slot]), BitConverter.UInt32BitsToSingle((uint)(results[4 + 2 * slot] >> 32)), BitConverter.UInt32BitsToSingle((uint)results[5 + 2 * slot]));
}

public static unsafe class Engine {
        private sealed class Timer {
                public ulong At;
                public ulong Every;
                public Action Run;
        }

        private sealed class Listener {
                public string Name;
                public bool Once;
                public Action<object[]> Run;
        }

        private static ulong now;
        private static ulong lastId;
        private static readonly SortedDictionary<ulong, Timer> timers = new();
        private static readonly SortedDictionary<ulong, Action> ticks = new();
        private static readonly List<Action> stops = new();
        private static readonly SortedDictionary<ulong, Action<int>> keyDowns = new();
        private static readonly SortedDictionary<ulong, Action<int>> keyUps = new();
        private static readonly byte[] keys = new byte[32];
        private static readonly byte[] pressed = new byte[32];
        private static readonly SortedDictionary<ulong, Listener> listeners = new();
        private static readonly Dictionary<string, Func<object[], object>> exports = new();
        private static string invoking = "";

        private static void Write(int level, string text)
        {
                byte[] bytes = Encoding.UTF8.GetBytes(text);
                fixed (byte* at = bytes) {
                        EngineHost.Log(level, at, (uint)bytes.Length);
                }
        }

        private static void Guarded(string what, Action run)
        {
                try {
                        run();
                } catch (Exception error) {
                        Write(2, what + " threw: " + error.Message);
                }
        }

        internal static string Text(object value)
        {
                switch (value) {
                case null:
                        return "nil";
                case bool flag:
                        return flag ? "true" : "false";
                case float single:
                        return single.ToString("0.00", CultureInfo.InvariantCulture);
                case double number:
                        return number.ToString("0.00", CultureInfo.InvariantCulture);
                case string text:
                        return text;
                case byte[] bytes:
                        return Encoding.UTF8.GetString(bytes);
                case IDictionary map: {
                        StringBuilder output = new StringBuilder("{");
                        foreach (DictionaryEntry pair in map) {
                                output.Append(output.Length > 1 ? ", " : "").Append(Text(pair.Key)).Append(": ").Append(Text(pair.Value));
                        }
                        return output.Append('}').ToString();
                }
                case IList list: {
                        StringBuilder output = new StringBuilder("[");
                        foreach (object item in list) {
                                output.Append(output.Length > 1 ? ", " : "").Append(Text(item));
                        }
                        return output.Append(']').ToString();
                }
                case IFormattable formattable:
                        return formattable.ToString(null, CultureInfo.InvariantCulture);
                default:
                        return value.ToString();
                }
        }

        private static string Joined(object[] values)
        {
                StringBuilder output = new StringBuilder();
                foreach (object value in values) {
                        output.Append(output.Length > 0 ? " " : "").Append(Text(value));
                }
                return output.ToString();
        }

        private static void Big(List<byte> output, ulong value, int size)
        {
                for (int shift = (size - 1) * 8; shift >= 0; shift -= 8) {
                        output.Add((byte)(value >> shift));
                }
        }

        private static void Sized(List<byte> output, byte small, byte b8, byte b16, byte b32, int size, int smallMost)
        {
                if (size <= smallMost && small != 0) {
                        output.Add((byte)(small | size));
                } else if (size <= 0xFF && b8 != 0) {
                        output.Add(b8);
                        Big(output, (ulong)size, 1);
                } else if (size <= 0xFFFF) {
                        output.Add(b16);
                        Big(output, (ulong)size, 2);
                } else {
                        output.Add(b32);
                        Big(output, (ulong)size, 4);
                }
        }

        private static void Little(List<byte> output, ulong value, int size)
        {
                for (int shift = 0; shift < size * 8; shift += 8) {
                        output.Add((byte)(value >> shift));
                }
        }

        private static void Pack(List<byte> output, object value, int depth)
        {
                if (depth > 32 || value == null) {
                        output.Add(0xC0);
                        return;
                }
                switch (value) {
                case bool flag:
                        output.Add((byte)(flag ? 0xC3 : 0xC2));
                        break;
                case string text: {
                        byte[] bytes = Encoding.UTF8.GetBytes(text);
                        Sized(output, 0xA0, 0xD9, 0xDA, 0xDB, bytes.Length, 31);
                        output.AddRange(bytes);
                        break;
                }
                case byte[] bytes:
                        Sized(output, 0, 0xC4, 0xC5, 0xC6, bytes.Length, 0);
                        output.AddRange(bytes);
                        break;
                case float single:
                        output.Add(0xCB);
                        Big(output, BitConverter.DoubleToUInt64Bits(single), 8);
                        break;
                case double number:
                        output.Add(0xCB);
                        Big(output, BitConverter.DoubleToUInt64Bits(number), 8);
                        break;
                case Vector3 vector:
                        output.Add(0xC7);
                        output.Add(12);
                        output.Add(21);
                        Little(output, BitConverter.SingleToUInt32Bits(vector.X), 4);
                        Little(output, BitConverter.SingleToUInt32Bits(vector.Y), 4);
                        Little(output, BitConverter.SingleToUInt32Bits(vector.Z), 4);
                        break;
                case Entity entity:
                        output.Add(0xD8);
                        output.Add(30);
                        Little(output, entity.Low, 8);
                        Little(output, entity.High, 8);
                        break;
                case ulong large when large > long.MaxValue:
                        output.Add(0xCF);
                        Big(output, large, 8);
                        break;
                case sbyte or byte or short or ushort or int or uint or long or ulong: {
                        long integer = Convert.ToInt64(value, CultureInfo.InvariantCulture);
                        if (integer >= 0 && integer <= 0x7F) {
                                output.Add((byte)integer);
                        } else if (integer < 0 && integer >= -32) {
                                output.Add((byte)(sbyte)integer);
                        } else {
                                output.Add(0xD3);
                                Big(output, (ulong)integer, 8);
                        }
                        break;
                }
                case IDictionary map:
                        Sized(output, 0x80, 0, 0xDE, 0xDF, map.Count, 15);
                        foreach (DictionaryEntry pair in map) {
                                Pack(output, pair.Key, depth + 1);
                                Pack(output, pair.Value, depth + 1);
                        }
                        break;
                case IList list:
                        Sized(output, 0x90, 0, 0xDC, 0xDD, list.Count, 15);
                        foreach (object item in list) {
                                Pack(output, item, depth + 1);
                        }
                        break;
                default:
                        output.Add(0xC0);
                        break;
                }
        }

        private static byte[] PackArgs(object[] args)
        {
                List<byte> output = new List<byte>();
                Sized(output, 0x90, 0, 0xDC, 0xDD, args.Length, 15);
                foreach (object arg in args) {
                        Pack(output, arg, 0);
                }
                return output.ToArray();
        }

        private sealed class Reader {
                private readonly byte[] data;
                private int at;
                public bool Failed;

                public Reader(byte[] data, int at)
                {
                        this.data = data;
                        this.at = at;
                }

                private bool Has(ulong size)
                {
                        Failed = Failed || size > (ulong)(data.Length - at);
                        return !Failed;
                }

                private ulong Read(int size)
                {
                        ulong value = 0;
                        if (!Has((ulong)size)) {
                                return 0;
                        }
                        for (int i = 0; i < size; i++) {
                                value = value << 8 | data[at++];
                        }
                        return value;
                }

                private byte[] Take(ulong size)
                {
                        if (!Has(size)) {
                                return Array.Empty<byte>();
                        }
                        byte[] output = new byte[size];
                        Array.Copy(data, at, output, 0, (int)size);
                        at += (int)size;
                        return output;
                }

                private static object Extension(sbyte type, byte[] bytes)
                {
                        if (type == 21 && bytes.Length >= 12) {
                                return new Vector3(BitConverter.ToSingle(bytes, 0), BitConverter.ToSingle(bytes, 4), BitConverter.ToSingle(bytes, 8));
                        }
                        if (type == 30 && bytes.Length == 16) {
                                return new Entity(BitConverter.ToUInt64(bytes, 0), BitConverter.ToUInt64(bytes, 8));
                        }
                        return null;
                }

                private object[] Items(ulong count, int depth)
                {
                        if (count > (ulong)(data.Length - at)) {
                                Failed = true;
                                return Array.Empty<object>();
                        }
                        object[] output = new object[count];
                        for (ulong i = 0; i < count && !Failed; i++) {
                                output[i] = Next(depth + 1);
                        }
                        return output;
                }

                private Dictionary<string, object> Pairs(ulong count, int depth)
                {
                        Dictionary<string, object> output = new Dictionary<string, object>();
                        if (count > (ulong)(data.Length - at)) {
                                Failed = true;
                                return output;
                        }
                        for (ulong i = 0; i < count && !Failed; i++) {
                                object key = Next(depth + 1);
                                output[Text(key)] = Next(depth + 1);
                        }
                        return output;
                }

                public object Next(int depth)
                {
                        if (!Has(1) || depth > 32) {
                                Failed = true;
                                return null;
                        }
                        byte lead = data[at++];
                        if (lead <= 0x7F) {
                                return (long)lead;
                        }
                        if (lead >= 0xE0) {
                                return (long)(sbyte)lead;
                        }
                        if ((lead & 0xE0) == 0xA0) {
                                return Encoding.UTF8.GetString(Take((ulong)(lead & 0x1F)));
                        }
                        if ((lead & 0xF0) == 0x90) {
                                return Items((ulong)(lead & 0x0F), depth);
                        }
                        if ((lead & 0xF0) == 0x80) {
                                return Pairs((ulong)(lead & 0x0F), depth);
                        }
                        switch (lead) {
                        case 0xC0:
                                return null;
                        case 0xC2:
                                return false;
                        case 0xC3:
                                return true;
                        case 0xC4:
                        case 0xC5:
                        case 0xC6:
                                return Take(Read(1 << (lead - 0xC4)));
                        case 0xC7:
                        case 0xC8:
                        case 0xC9: {
                                ulong size = Read(1 << (lead - 0xC7));
                                sbyte type = (sbyte)Read(1);
                                return Extension(type, Take(size));
                        }
                        case 0xCA:
                                return (double)BitConverter.UInt32BitsToSingle((uint)Read(4));
                        case 0xCB:
                                return BitConverter.UInt64BitsToDouble(Read(8));
                        case 0xCC:
                        case 0xCD:
                        case 0xCE:
                        case 0xCF:
                                return (long)Read(1 << (lead - 0xCC));
                        case 0xD0:
                                return (long)(sbyte)Read(1);
                        case 0xD1:
                                return (long)(short)Read(2);
                        case 0xD2:
                                return (long)(int)Read(4);
                        case 0xD3:
                                return (long)Read(8);
                        case 0xD4:
                        case 0xD5:
                        case 0xD6:
                        case 0xD7:
                        case 0xD8: {
                                sbyte type = (sbyte)Read(1);
                                return Extension(type, Take(1ul << (lead - 0xD4)));
                        }
                        case 0xD9:
                        case 0xDA:
                        case 0xDB:
                                return Encoding.UTF8.GetString(Take(Read(1 << (lead - 0xD9))));
                        case 0xDC:
                        case 0xDD:
                                return Items(Read(lead == 0xDC ? 2 : 4), depth);
                        case 0xDE:
                        case 0xDF:
                                return Pairs(Read(lead == 0xDE ? 2 : 4), depth);
                        default:
                                Failed = true;
                                return null;
                        }
                }
        }

        private static object Unpack(byte[] data, int at)
        {
                Reader reader = new Reader(data, at);
                object output = reader.Next(0);
                return reader.Failed ? null : output;
        }

        private static object[] UnpackArgs(byte[] data, int at) => Unpack(data, at) as object[] ?? Array.Empty<object>();

        private static string Received(byte[] record, ref int at)
        {
                if (record.Length - at < 4) {
                        at = record.Length;
                        return "";
                }
                int size = (int)Math.Min(BitConverter.ToUInt32(record, at), (uint)(record.Length - at - 4));
                at += 4;
                string output = Encoding.UTF8.GetString(record, at, size);
                at += size;
                return output;
        }

        private static byte[] Pulled(int which)
        {
                byte[] record = new byte[512];
                int size = 0;
                for (int round = 0; round < 2; round++) {
                        fixed (byte* at = record) {
                                size = which == 0 ? EngineHost.NextEvent(at, (uint)record.Length) : which == 1 ? EngineHost.ExportArgs(at, (uint)record.Length) : EngineHost.ExportResult(at, (uint)record.Length);
                        }
                        if (size <= record.Length) {
                                break;
                        }
                        record = new byte[size];
                }
                Array.Resize(ref record, size > 0 ? Math.Min(size, record.Length) : 0);
                return record;
        }

        public static T To<T>(object value)
        {
                if (value is T same) {
                        return same;
                }
                Type type = typeof(T);
                double number = value switch {
                        long integer => integer,
                        double real => real,
                        bool flag => flag ? 1 : 0,
                        _ => 0,
                };
                if (type == typeof(int)) {
                        return (T)(object)(int)number;
                }
                if (type == typeof(uint)) {
                        return (T)(object)(uint)(value is long whole ? whole : (long)number);
                }
                if (type == typeof(long)) {
                        return (T)(object)(value is long whole ? whole : (long)number);
                }
                if (type == typeof(ulong)) {
                        return (T)(object)(ulong)(value is long whole ? whole : (long)number);
                }
                if (type == typeof(short)) {
                        return (T)(object)(short)number;
                }
                if (type == typeof(ushort)) {
                        return (T)(object)(ushort)number;
                }
                if (type == typeof(byte)) {
                        return (T)(object)(byte)number;
                }
                if (type == typeof(sbyte)) {
                        return (T)(object)(sbyte)number;
                }
                if (type == typeof(float)) {
                        return (T)(object)(float)number;
                }
                if (type == typeof(double)) {
                        return (T)(object)number;
                }
                if (type == typeof(bool)) {
                        return (T)(object)(number != 0);
                }
                if (type == typeof(string)) {
                        return (T)(object)(value is byte[] bytes ? Encoding.UTF8.GetString(bytes) : "");
                }
                if (type == typeof(Vector3) && value is object[] items && items.Length >= 3) {
                        return (T)(object)new Vector3(To<float>(items[0]), To<float>(items[1]), To<float>(items[2]));
                }
                return default;
        }

        private static T Arg<T>(object[] args, int index) => To<T>(index < args.Length ? args[index] : null);

        private static Func<bool> Listen(string name, bool once, Action<object[]> run)
        {
                ulong id = ++lastId;
                listeners[id] = new Listener { Name = name, Once = once, Run = run };
                return () => listeners.Remove(id);
        }

        private static void Events()
        {
                for (byte[] record = Pulled(0); record.Length > 0; record = Pulled(0)) {
                        int at = 0;
                        string from = Received(record, ref at);
                        string name = Received(record, ref at);
                        object[] args = UnpackArgs(record, at);
                        List<ulong> heard = new List<ulong>();
                        foreach (KeyValuePair<ulong, Listener> pair in listeners) {
                                if (pair.Value.Name == name) {
                                        heard.Add(pair.Key);
                                }
                        }
                        foreach (ulong id in heard) {
                                if (!listeners.TryGetValue(id, out Listener listener)) {
                                        continue;
                                }
                                if (listener.Once) {
                                        listeners.Remove(id);
                                }
                                invoking = from;
                                Guarded("The " + name + " handler", () => listener.Run(args));
                        }
                        invoking = "";
                }
        }

        [UnmanagedCallersOnly(EntryPoint = "__engine_start")]
        private static void EngineStart()
        {
                now = NowMs();
                fixed (byte* at = keys) {
                        EngineHost.Keys(at, (uint)keys.Length);
                }
                Guarded("The resource's start", Resource.Start);
        }

        [UnmanagedCallersOnly(EntryPoint = "__engine_tick")]
        private static void EngineTick(long time)
        {
                try {
                        now = (ulong)time;
                        Events();
                        byte[] current = new byte[32];
                        fixed (byte* at = current) {
                                EngineHost.Keys(at, (uint)current.Length);
                        }
                        List<(int Key, bool Down)> changes = new List<(int, bool)>();
                        for (int vk = 1; vk < 256; vk++) {
                                bool was = (keys[vk >> 3] >> (vk & 7) & 1) != 0;
                                bool down = (current[vk >> 3] >> (vk & 7) & 1) != 0;
                                if (was != down) {
                                        changes.Add((vk, down));
                                }
                        }
                        for (int i = 0; i < 32; i++) {
                                pressed[i] = (byte)(current[i] & ~keys[i]);
                                keys[i] = current[i];
                        }
                        foreach ((int key, bool down) in changes) {
                                foreach (Action<int> run in new List<Action<int>>((down ? keyDowns : keyUps).Values)) {
                                        Guarded(down ? "An OnKeyDown handler" : "An OnKeyUp handler", () => run(key));
                                }
                        }
                        foreach (Action run in new List<Action>(ticks.Values)) {
                                Guarded("An OnTick handler", run);
                        }
                        List<ulong> due = new List<ulong>();
                        foreach (KeyValuePair<ulong, Timer> pair in timers) {
                                if (pair.Value.At <= now) {
                                        due.Add(pair.Key);
                                }
                        }
                        foreach (ulong id in due) {
                                if (!timers.TryGetValue(id, out Timer timer)) {
                                        continue;
                                }
                                if (timer.Every != 0) {
                                        timer.At = now + timer.Every;
                                } else {
                                        timers.Remove(id);
                                }
                                Guarded("A timer", timer.Run);
                        }
                } catch (Exception error) {
                        Write(2, "The tick threw: " + error.Message);
                }
        }

        [UnmanagedCallersOnly(EntryPoint = "__engine_export")]
        private static void EngineExport()
        {
                byte[] reply = Array.Empty<byte>();
                bool ok = false;
                try {
                        byte[] record = Pulled(1);
                        int at = 0;
                        string caller = Received(record, ref at);
                        string name = Received(record, ref at);
                        object[] args = UnpackArgs(record, at);
                        List<byte> output = new List<byte>();
                        if (!exports.TryGetValue(name, out Func<object[], object> function)) {
                                Pack(output, "there is no export named " + name, 0);
                        } else {
                                string outer = invoking;
                                invoking = caller;
                                try {
                                        Pack(output, function(args), 0);
                                        ok = true;
                                } catch (Exception error) {
                                        output.Clear();
                                        Pack(output, "the export threw: " + error.Message, 0);
                                }
                                invoking = outer;
                        }
                        reply = output.ToArray();
                } catch (Exception error) {
                        List<byte> output = new List<byte>();
                        Pack(output, "the export threw: " + error.Message, 0);
                        reply = output.ToArray();
                        ok = false;
                }
                fixed (byte* at = reply) {
                        EngineHost.ExportReturn(ok ? 1 : 0, at, (uint)reply.Length);
                }
        }

        [UnmanagedCallersOnly(EntryPoint = "__engine_stop")]
        private static void EngineStop()
        {
                foreach (Action run in stops) {
                        Guarded("An OnStop handler", run);
                }
        }

        public static void Log(params object[] values) => Write(0, Joined(values));

        public static void Warn(params object[] values) => Write(1, Joined(values));

        public static void Error(params object[] values) => Write(2, Joined(values));

        public static void Notify(string text)
        {
                byte[] bytes = Encoding.UTF8.GetBytes(text ?? "");
                fixed (byte* at = bytes) {
                        EngineHost.Notify(at, (uint)bytes.Length);
                }
        }

        public static ulong NowMs() => (ulong)EngineHost.Now();

        public static ulong SetTimeout(ulong ms, Action run)
        {
                ulong id = ++lastId;
                timers[id] = new Timer { At = now + ms, Every = 0, Run = run };
                return id;
        }

        public static ulong SetInterval(ulong ms, Action run)
        {
                ulong id = ++lastId;
                ulong every = ms != 0 ? ms : 1;
                timers[id] = new Timer { At = now + every, Every = every, Run = run };
                return id;
        }

        public static bool ClearTimer(ulong id) => timers.Remove(id);

        public static ulong OnTick(Action run)
        {
                ulong id = ++lastId;
                ticks[id] = run;
                return id;
        }

        public static bool OffTick(ulong id) => ticks.Remove(id);

        public static void OnStop(Action run) => stops.Add(run);

        public static Func<bool> OnKeyDown(Action<int> run)
        {
                ulong id = ++lastId;
                keyDowns[id] = run;
                return () => keyDowns.Remove(id);
        }

        public static Func<bool> OnKeyUp(Action<int> run)
        {
                ulong id = ++lastId;
                keyUps[id] = run;
                return () => keyUps.Remove(id);
        }

        public static bool IsKeyDown(int vk) => vk > 0 && vk < 256 && (keys[vk >> 3] >> (vk & 7) & 1) != 0;

        public static bool IsKeyJustPressed(int vk) => vk > 0 && vk < 256 && (pressed[vk >> 3] >> (vk & 7) & 1) != 0;

        public static uint Joaat(string text)
        {
                uint hash = 0;
                foreach (byte c in Encoding.UTF8.GetBytes(text ?? "")) {
                        hash += (byte)(c >= 'A' && c <= 'Z' ? c + 32 : c);
                        hash += hash << 10;
                        hash ^= hash >> 6;
                }
                hash += hash << 3;
                hash ^= hash >> 11;
                hash += hash << 15;
                return hash;
        }

        public static T? GetGlobal<T>(string script, uint offset) where T : unmanaged
        {
                T value = default;
                if (sizeof(T) > 16 || EngineHost.Global(Joaat(script), offset, (uint)sizeof(T), &value, 0) == 0) {
                        return null;
                }
                return value;
        }

        public static bool SetGlobal<T>(string script, uint offset, T value) where T : unmanaged => sizeof(T) <= 16 && EngineHost.Global(Joaat(script), offset, (uint)sizeof(T), &value, 1) != 0;

        public static Func<bool> On(string name, Action handler) => Listen(name, false, args => handler());

        public static Func<bool> On(string name, Action<object[]> handler) => Listen(name, false, handler);

        public static Func<bool> On<T1>(string name, Action<T1> handler) => Listen(name, false, args => handler(Arg<T1>(args, 0)));

        public static Func<bool> On<T1, T2>(string name, Action<T1, T2> handler) => Listen(name, false, args => handler(Arg<T1>(args, 0), Arg<T2>(args, 1)));

        public static Func<bool> On<T1, T2, T3>(string name, Action<T1, T2, T3> handler) => Listen(name, false, args => handler(Arg<T1>(args, 0), Arg<T2>(args, 1), Arg<T3>(args, 2)));

        public static Func<bool> On<T1, T2, T3, T4>(string name, Action<T1, T2, T3, T4> handler) => Listen(name, false, args => handler(Arg<T1>(args, 0), Arg<T2>(args, 1), Arg<T3>(args, 2), Arg<T4>(args, 3)));

        public static Func<bool> Once(string name, Action handler) => Listen(name, true, args => handler());

        public static Func<bool> Once(string name, Action<object[]> handler) => Listen(name, true, handler);

        public static Func<bool> Once<T1>(string name, Action<T1> handler) => Listen(name, true, args => handler(Arg<T1>(args, 0)));

        public static Func<bool> Once<T1, T2>(string name, Action<T1, T2> handler) => Listen(name, true, args => handler(Arg<T1>(args, 0), Arg<T2>(args, 1)));

        public static Func<bool> Once<T1, T2, T3>(string name, Action<T1, T2, T3> handler) => Listen(name, true, args => handler(Arg<T1>(args, 0), Arg<T2>(args, 1), Arg<T3>(args, 2)));

        public static Func<bool> Once<T1, T2, T3, T4>(string name, Action<T1, T2, T3, T4> handler) => Listen(name, true, args => handler(Arg<T1>(args, 0), Arg<T2>(args, 1), Arg<T3>(args, 2), Arg<T4>(args, 3)));

        public static bool EmitTo(string resource, string name, params object[] args)
        {
                byte[] to = Encoding.UTF8.GetBytes(resource ?? "");
                byte[] called = Encoding.UTF8.GetBytes(name ?? "");
                byte[] data = PackArgs(args);
                fixed (byte* toAt = to) {
                        fixed (byte* nameAt = called) {
                                fixed (byte* dataAt = data) {
                                        return EngineHost.Emit(toAt, (uint)to.Length, nameAt, (uint)called.Length, dataAt, (uint)data.Length) != 0;
                                }
                        }
                }
        }

        public static bool Emit(string name, params object[] args) => EmitTo("", name, args);

        public static void AddExport(string name, Func<object[], object> function) => exports[name] = function;

        public static void AddExport(string name, Action function) => exports[name] = args => {
                function();
                return null;
        };

        public static void AddExport<T1>(string name, Action<T1> function) => exports[name] = args => {
                function(Arg<T1>(args, 0));
                return null;
        };

        public static void AddExport<T1, T2>(string name, Action<T1, T2> function) => exports[name] = args => {
                function(Arg<T1>(args, 0), Arg<T2>(args, 1));
                return null;
        };

        public static void AddExport<TResult>(string name, Func<TResult> function) => exports[name] = args => function();

        public static void AddExport<T1, TResult>(string name, Func<T1, TResult> function) => exports[name] = args => function(Arg<T1>(args, 0));

        public static void AddExport<T1, T2, TResult>(string name, Func<T1, T2, TResult> function) => exports[name] = args => function(Arg<T1>(args, 0), Arg<T2>(args, 1));

        public static void AddExport<T1, T2, T3, TResult>(string name, Func<T1, T2, T3, TResult> function) => exports[name] = args => function(Arg<T1>(args, 0), Arg<T2>(args, 1), Arg<T3>(args, 2));

        public static Result CallExport(string resource, string name, params object[] args)
        {
                byte[] target = Encoding.UTF8.GetBytes(resource ?? "");
                byte[] called = Encoding.UTF8.GetBytes(name ?? "");
                byte[] data = PackArgs(args);
                int status;
                fixed (byte* targetAt = target) {
                        fixed (byte* nameAt = called) {
                                fixed (byte* dataAt = data) {
                                        status = EngineHost.ExportCall(targetAt, (uint)target.Length, nameAt, (uint)called.Length, dataAt, (uint)data.Length);
                                }
                        }
                }
                object value = Unpack(Pulled(2), 0);
                return status == 1 ? new Result { Ok = true, Value = value, Error = "" } : new Result { Ok = false, Value = null, Error = value as string ?? "" };
        }

        public static string GetCurrentResourceName()
        {
                byte[] name = new byte[128];
                int size;
                fixed (byte* at = name) {
                        size = EngineHost.ResourceName(at, (uint)name.Length);
                }
                return size > 0 && size <= name.Length ? Encoding.UTF8.GetString(name, 0, size) : "";
        }

        public static string GetResourceMetadata(string resource, string key)
        {
                byte[] target = Encoding.UTF8.GetBytes(resource ?? "");
                byte[] wanted = Encoding.UTF8.GetBytes(key ?? "");
                byte[] value = new byte[1024];
                int size;
                fixed (byte* targetAt = target) {
                        fixed (byte* keyAt = wanted) {
                                fixed (byte* valueAt = value) {
                                        size = EngineHost.Metadata(targetAt, (uint)target.Length, keyAt, (uint)wanted.Length, valueAt, (uint)value.Length);
                                }
                        }
                }
                return size < 0 ? null : Encoding.UTF8.GetString(value, 0, Math.Min(size, value.Length));
        }

        public static string GetInvokingResource() => invoking;
}
