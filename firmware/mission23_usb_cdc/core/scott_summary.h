#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef bool (*scott_summary_line_t)(void *context,const char *line);
// Owner-task only; bounded static workspace. No transport or DSP authority.
// Validates supported XML subset before emitting any interpreted configuration.
bool scott_summary(const char *xml,size_t bytes,scott_summary_line_t line,void *context);
// Assignment label only; never a physical-port binding.
const char *scott_saved_channel_name(bool output,int assigned_cn);

// Read-only, owner-task visitor over the same validated saved-XML subset.
// Attribute values are valid only during the callback; closing events have no attributes.
typedef struct { char key[32],value[256]; } scott_xml_attribute_t;
typedef bool (*scott_profile_element_t)(void *context,const char *tag,const char *parent,
    unsigned depth,const scott_xml_attribute_t *attributes,unsigned count,bool closing);
bool scott_profile_visit(const char *xml,size_t bytes,scott_profile_element_t visit,void *context);
