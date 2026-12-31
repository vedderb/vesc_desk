/* VESC Desk: what is needed to make another terminal that goes on where this one is */

#include "vterm_internal.h"

#include <stdio.h>

int vterm_is_between_sequences(const VTerm *vt)
{
  // The first number in the data of the UTF-8 decoder is how many bytes are missing
  return vt->parser.state == NORMAL && !vt->parser.in_esc && (!vt->state || *(const int *)vt->state->encoding_utf8.data == 0);
}

int vterm_state_is_continuation(const VTermState *state, int altscreen, int row)
{
  const VTermLineInfo *info = state->lineinfos[altscreen ? 1 : 0];
  return info && row >= 0 && row < state->rows && info[row].continuation;
}

int vterm_state_count_resets(const VTermState *state)
{
  return state->resets;
}

int vterm_state_has_bracketed_paste(const VTermState *state)
{
  return state->mode.bracketpaste;
}

VTermPos vterm_state_get_savedpos(const VTermState *state)
{
  return state->saved.pos;
}

size_t vterm_state_write_modes(const VTermState *state, char *buffer, size_t len)
{
  size_t at = 0;
#define WRITE(...) \
  do { \
    int count = snprintf(buffer + at, len - at, __VA_ARGS__); \
    if(count < 0 || (size_t)count >= len - at) { buffer[at] = 0; return at; } \
    at += count; \
  } while(0)

  if(!len)
    return 0;
  buffer[0] = 0;

  if(state->mode.leftrightmargin)
    WRITE("\x1b[?69h\x1b[%d;%ds", SCROLLREGION_LEFT(state) + 1, SCROLLREGION_RIGHT(state));
  if(state->scrollregion_top > 0 || SCROLLREGION_BOTTOM(state) < state->rows)
    WRITE("\x1b[%d;%dr", state->scrollregion_top + 1, SCROLLREGION_BOTTOM(state));

  // Lines are drawn with letters of another set
  static const char sets[] = "()*+";
  const VTermEncoding *drawing = vterm_lookup_encoding(ENC_SINGLE_94, '0');
  for(int i = 0; i < 4; i++)
    if(state->encoding[i].enc == drawing)
      WRITE("\x1b%c0", sets[i]);
  if(state->gl_set == 1)
    WRITE("\x0e");

  if(state->mode.keypad)      WRITE("\x1b=");
  if(state->mode.cursor)      WRITE("\x1b[?1h");
  if(!state->mode.autowrap)   WRITE("\x1b[?7l");
  if(state->mode.insert)      WRITE("\x1b[4h");
  if(state->mode.newline)     WRITE("\x1b[20h");
  if(state->mode.screen)      WRITE("\x1b[?5h");
  if(state->mode.bracketpaste) WRITE("\x1b[?2004h");
  if(state->mode.report_focus) WRITE("\x1b[?1004h");
  if(state->mouse_flags)
    WRITE("\x1b[?%dh", state->mouse_flags & MOUSE_WANT_MOVE ? 1003 : state->mouse_flags & MOUSE_WANT_DRAG ? 1002 : 1000);
  if(state->mouse_protocol != MOUSE_X10)
    WRITE("\x1b[?%dh", state->mouse_protocol == MOUSE_UTF8 ? 1005 : state->mouse_protocol == MOUSE_SGR ? 1006 : 1015);
  if(state->mode.cursor_shape)
    WRITE("\x1b[%d q", 2 * state->mode.cursor_shape - (state->mode.cursor_blink ? 1 : 0));
  if(!state->mode.cursor_visible)
    WRITE("\x1b[?25l");

  // This moves the cursor, and the rows count from the region then
  if(state->mode.origin)
    WRITE("\x1b[?6h");
  WRITE("\x1b[%d;%dH", state->pos.row + 1 - (state->mode.origin ? state->scrollregion_top : 0),
      state->pos.col + 1 - (state->mode.origin ? SCROLLREGION_LEFT(state) : 0));
#undef WRITE
  return at;
}
