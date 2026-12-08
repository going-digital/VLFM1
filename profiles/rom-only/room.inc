/* Lightweight stereo room for the ROM-only profile. The patch controls the
 * send. The feedback network uses independent prime lengths,
 * a one-pole damper, and alternating output polarity for stereo spread. */
enum { ROM_ROOM_LINES = 4, ROM_ROOM_LONGEST = 1801 };
static struct {
    float line[ROM_ROOM_LINES][ROM_ROOM_LONGEST];
    float damp[ROM_ROOM_LINES];
    uint16_t cursor[ROM_ROOM_LINES];
} rom_room;

static void rom_room_sample(float input, float *left, float *right)
{
    static const uint16_t lengths[ROM_ROOM_LINES] = {1327, 1483, 1667, 1801};
    for (unsigned n = 0; n < ROM_ROOM_LINES; n++) {
        uint16_t cursor = rom_room.cursor[n];
        float delayed = rom_room.line[n][cursor];
        rom_room.damp[n] += 0.38f * (delayed - rom_room.damp[n]);
        rom_room.line[n][cursor] = input + 0.67f * rom_room.damp[n];
        rom_room.cursor[n] = cursor + 1u < lengths[n] ? cursor + 1u : 0u;
        *left += (n & 1 ? -0.19f : 0.19f) * delayed;
        *right += (n < 2 ? 0.19f : -0.19f) * delayed;
    }
}
