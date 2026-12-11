#ifndef __PARSE_H__
#define __PARSE_H__

#include "srtypes.h"
#include "errors.h"

error_code metadata_parser_init(MetadataParser **parser, const char *rules_file);
void metadata_parser_parse(MetadataParser *parser, TRACK_INFO *ti);
void metadata_parser_free(MetadataParser **parser);

#endif //__PARSE_H__
