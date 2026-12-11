#include "pg_query.h"
#include "postgres_deparse.h"
#include "xxhash/xxhash.h"
#include <ruby.h>

void raise_ruby_parse_error(PgQueryProtobufParseResult result);
void raise_ruby_normalize_error(PgQueryNormalizeResult result);
void raise_ruby_fingerprint_error(PgQueryFingerprintResult result);
void raise_ruby_scan_error(PgQueryScanResult result);
void raise_ruby_split_error(PgQuerySplitResult result);
void raise_ruby_summary_error(PgQuerySummaryParseResult result);

VALUE pg_query_ruby_parse_protobuf(int argc, VALUE *argv, VALUE self);
VALUE pg_query_ruby_deparse_protobuf(VALUE self, VALUE input);
VALUE pg_query_ruby_deparse_protobuf_opts(VALUE self, VALUE input, VALUE pretty_print, VALUE comments, VALUE indent_size, VALUE max_line_length, VALUE trailing_newline, VALUE commas_start_of_line);
VALUE pg_query_ruby_deparse_comments_for_query(VALUE self, VALUE input);
VALUE pg_query_ruby_normalize(VALUE self, VALUE input);
VALUE pg_query_ruby_fingerprint(int argc, VALUE *argv, VALUE self);
VALUE pg_query_ruby_scan(VALUE self, VALUE input);
VALUE pg_query_ruby_split_with_parser(VALUE self, VALUE input);
VALUE pg_query_ruby_summary(VALUE self, VALUE input, VALUE parser_options, VALUE truncate_limit);
VALUE pg_query_ruby_hash_xxh3_64(VALUE self, VALUE input, VALUE seed);

__attribute__((visibility ("default"))) void Init_pg_query(void)
{
	VALUE cPgQuery;

	cPgQuery = rb_const_get(rb_cObject, rb_intern("PgQuery"));

	rb_define_singleton_method(cPgQuery, "parse_protobuf", pg_query_ruby_parse_protobuf, -1);
	rb_define_singleton_method(cPgQuery, "deparse_protobuf", pg_query_ruby_deparse_protobuf, 1);
	rb_define_singleton_method(cPgQuery, "deparse_protobuf_opts", pg_query_ruby_deparse_protobuf_opts, 7);
	rb_define_singleton_method(cPgQuery, "deparse_comments_for_query", pg_query_ruby_deparse_comments_for_query, 1);
	rb_define_singleton_method(cPgQuery, "normalize", pg_query_ruby_normalize, 1);
	rb_define_singleton_method(cPgQuery, "fingerprint", pg_query_ruby_fingerprint, -1);
	rb_define_singleton_method(cPgQuery, "_raw_scan", pg_query_ruby_scan, 1);
	rb_define_singleton_method(cPgQuery, "_raw_split_with_parser", pg_query_ruby_split_with_parser, 1);
	rb_define_singleton_method(cPgQuery, "_raw_summary", pg_query_ruby_summary, 3);
	rb_define_singleton_method(cPgQuery, "hash_xxh3_64", pg_query_ruby_hash_xxh3_64, 2);
	rb_define_const(cPgQuery, "PG_VERSION", rb_str_new2(PG_VERSION));
	rb_define_const(cPgQuery, "PG_MAJORVERSION", rb_str_new2(PG_MAJORVERSION));
	rb_define_const(cPgQuery, "PG_VERSION_NUM", INT2NUM(PG_VERSION_NUM));
	rb_define_const(cPgQuery, "PARSE_DEFAULT", INT2NUM(PG_QUERY_PARSE_DEFAULT));
	rb_define_const(cPgQuery, "PARSE_TYPE_NAME", INT2NUM(PG_QUERY_PARSE_TYPE_NAME));
	rb_define_const(cPgQuery, "PARSE_PLPGSQL_EXPR", INT2NUM(PG_QUERY_PARSE_PLPGSQL_EXPR));
	rb_define_const(cPgQuery, "PARSE_PLPGSQL_ASSIGN1", INT2NUM(PG_QUERY_PARSE_PLPGSQL_ASSIGN1));
	rb_define_const(cPgQuery, "PARSE_PLPGSQL_ASSIGN2", INT2NUM(PG_QUERY_PARSE_PLPGSQL_ASSIGN2));
	rb_define_const(cPgQuery, "PARSE_PLPGSQL_ASSIGN3", INT2NUM(PG_QUERY_PARSE_PLPGSQL_ASSIGN3));
	rb_define_const(cPgQuery, "DISABLE_BACKSLASH_QUOTE", INT2NUM(PG_QUERY_DISABLE_BACKSLASH_QUOTE));
	rb_define_const(cPgQuery, "DISABLE_STANDARD_CONFORMING_STRINGS", INT2NUM(PG_QUERY_DISABLE_STANDARD_CONFORMING_STRINGS));
	rb_define_const(cPgQuery, "DISABLE_ESCAPE_STRING_WARNING", INT2NUM(PG_QUERY_DISABLE_ESCAPE_STRING_WARNING));
	rb_define_const(cPgQuery, "FINGERPRINT_DEFAULT", INT2NUM(PG_QUERY_FINGERPRINT_DEFAULT));
	rb_define_const(cPgQuery, "FINGERPRINT_RANGEVAR_IGNORE_ALIASES", INT2NUM(PG_QUERY_FINGERPRINT_RANGEVAR_IGNORE_ALIASES));
	rb_define_const(cPgQuery, "FINGERPRINT_RANGEVAR_INCLUDE_SCHEMA", INT2NUM(PG_QUERY_FINGERPRINT_RANGEVAR_INCLUDE_SCHEMA));
	rb_define_const(cPgQuery, "FINGERPRINT_RANGEVAR_PG17_COMPAT", INT2NUM(PG_QUERY_FINGERPRINT_RANGEVAR_PG17_COMPAT));
	rb_define_const(cPgQuery, "FINGERPRINT_FULL_RELNAME", INT2NUM(PG_QUERY_FINGERPRINT_FULL_RELNAME));
}

void raise_ruby_parse_error(PgQueryProtobufParseResult result)
{
	VALUE cPgQuery, cParseError;
	VALUE args[4];

	cPgQuery    = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cParseError = rb_const_get_at(cPgQuery, rb_intern("ParseError"));

	args[0] = rb_utf8_str_new_cstr(result.error->message);
	args[1] = rb_str_new2(result.error->filename);
	args[2] = INT2NUM(result.error->lineno);
	args[3] = INT2NUM(result.error->cursorpos);

	pg_query_free_protobuf_parse_result(result);

	rb_exc_raise(rb_class_new_instance(4, args, cParseError));
}

void raise_ruby_deparse_error(PgQueryDeparseResult result)
{
	VALUE cPgQuery, cParseError;
	VALUE args[4];

	cPgQuery    = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cParseError = rb_const_get_at(cPgQuery, rb_intern("ParseError"));

	args[0] = rb_utf8_str_new_cstr(result.error->message);
	args[1] = rb_str_new2(result.error->filename);
	args[2] = INT2NUM(result.error->lineno);
	args[3] = INT2NUM(result.error->cursorpos);

	pg_query_free_deparse_result(result);

	rb_exc_raise(rb_class_new_instance(4, args, cParseError));
}

void raise_ruby_deparse_comments_error(PgQueryDeparseCommentsResult result)
{
	VALUE cPgQuery, cParseError;
	VALUE args[4];

	cPgQuery    = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cParseError = rb_const_get_at(cPgQuery, rb_intern("ParseError"));

	args[0] = rb_utf8_str_new_cstr(result.error->message);
	args[1] = rb_str_new2(result.error->filename);
	args[2] = INT2NUM(result.error->lineno);
	args[3] = INT2NUM(result.error->cursorpos);

	pg_query_free_deparse_comments_result(result);

	rb_exc_raise(rb_class_new_instance(4, args, cParseError));
}

void raise_ruby_normalize_error(PgQueryNormalizeResult result)
{
	VALUE cPgQuery, cParseError;
	VALUE args[4];

	cPgQuery    = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cParseError = rb_const_get_at(cPgQuery, rb_intern("ParseError"));

	args[0] = rb_utf8_str_new_cstr(result.error->message);
	args[1] = rb_str_new2(result.error->filename);
	args[2] = INT2NUM(result.error->lineno);
	args[3] = INT2NUM(result.error->cursorpos);

	pg_query_free_normalize_result(result);

	rb_exc_raise(rb_class_new_instance(4, args, cParseError));
}

void raise_ruby_fingerprint_error(PgQueryFingerprintResult result)
{
	VALUE cPgQuery, cParseError;
	VALUE args[4];

	cPgQuery    = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cParseError = rb_const_get_at(cPgQuery, rb_intern("ParseError"));

	args[0] = rb_utf8_str_new_cstr(result.error->message);
	args[1] = rb_str_new2(result.error->filename);
	args[2] = INT2NUM(result.error->lineno);
	args[3] = INT2NUM(result.error->cursorpos);

	pg_query_free_fingerprint_result(result);

	rb_exc_raise(rb_class_new_instance(4, args, cParseError));
}

void raise_ruby_scan_error(PgQueryScanResult result)
{
	VALUE cPgQuery, cScanError;
	VALUE args[4];

	cPgQuery   = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cScanError = rb_const_get_at(cPgQuery, rb_intern("ScanError"));

	args[0] = rb_utf8_str_new_cstr(result.error->message);
	args[1] = rb_str_new2(result.error->filename);
	args[2] = INT2NUM(result.error->lineno);
	args[3] = INT2NUM(result.error->cursorpos);

	pg_query_free_scan_result(result);

	rb_exc_raise(rb_class_new_instance(4, args, cScanError));
}

void raise_ruby_split_error(PgQuerySplitResult result)
{
	VALUE cPgQuery, cSplitError;
	VALUE args[4];

	cPgQuery   = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cSplitError = rb_const_get_at(cPgQuery, rb_intern("SplitError"));

	args[0] = rb_utf8_str_new_cstr(result.error->message);
	args[1] = rb_str_new2(result.error->filename);
	args[2] = INT2NUM(result.error->lineno);
	args[3] = INT2NUM(result.error->cursorpos);

	pg_query_free_split_result(result);

	rb_exc_raise(rb_class_new_instance(4, args, cSplitError));
}

void raise_ruby_summary_error(PgQuerySummaryParseResult result)
{
	VALUE cPgQuery, cParseError;
	VALUE args[4];

	cPgQuery    = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cParseError = rb_const_get_at(cPgQuery, rb_intern("ParseError"));

	args[0] = rb_utf8_str_new_cstr(result.error->message);
	args[1] = rb_str_new2(result.error->filename);
	args[2] = INT2NUM(result.error->lineno);
	args[3] = INT2NUM(result.error->cursorpos);

	pg_query_free_summary_parse_result(result);

	rb_exc_raise(rb_class_new_instance(4, args, cParseError));
}

/*
 * Reads the optional integer keyword arguments of a method (e.g. parser_options:),
 * defaulting each to 0 when not passed.
 */
#define MAX_INT_KWARGS 2
static void get_int_kwargs(VALUE kwargs, int count, const char **names, int *values)
{
	ID ids[MAX_INT_KWARGS];
	VALUE vals[MAX_INT_KWARGS];

	for (int i = 0; i < count; i++)
	{
		ids[i] = rb_intern(names[i]);
		values[i] = 0;
	}

	if (NIL_P(kwargs))
		return;

	rb_get_kwargs(kwargs, ids, 0, count, vals);

	for (int i = 0; i < count; i++)
	{
		if (vals[i] == Qundef)
			continue;
		Check_Type(vals[i], T_FIXNUM);
		values[i] = NUM2INT(vals[i]);
	}
}

/*
 * PgQuery.parse_protobuf(query, parser_options: PgQuery::PARSE_DEFAULT)
 */
VALUE pg_query_ruby_parse_protobuf(int argc, VALUE *argv, VALUE self)
{
	VALUE input, kwargs;
	const char *kwarg_names[] = {"parser_options"};
	int kwarg_values[1];

	rb_scan_args(argc, argv, "1:", &input, &kwargs);
	Check_Type(input, T_STRING);
	get_int_kwargs(kwargs, 1, kwarg_names, kwarg_values);

	VALUE output;
	PgQueryProtobufParseResult result = pg_query_parse_protobuf_opts(StringValueCStr(input), kwarg_values[0]);

	if (result.error) raise_ruby_parse_error(result);

	output = rb_ary_new();

	rb_ary_push(output, rb_str_new(result.parse_tree.data, result.parse_tree.len));
	rb_ary_push(output, rb_utf8_str_new_cstr(result.stderr_buffer));

	pg_query_free_protobuf_parse_result(result);

	return output;
}

VALUE pg_query_ruby_deparse_protobuf(VALUE self, VALUE input)
{
	Check_Type(input, T_STRING);

	VALUE output;
	PgQueryProtobuf pbuf = {0};
	PgQueryDeparseResult result = {0};

	pbuf.data = StringValuePtr(input);
	pbuf.len = RSTRING_LEN(input);
	result = pg_query_deparse_protobuf(pbuf);

	if (result.error) raise_ruby_deparse_error(result);

	output = rb_utf8_str_new_cstr(result.query);

	pg_query_free_deparse_result(result);

	return output;
}

VALUE pg_query_ruby_deparse_protobuf_opts(VALUE self, VALUE input, VALUE pretty_print, VALUE comments, VALUE indent_size, VALUE max_line_length, VALUE trailing_newline, VALUE commas_start_of_line)
{
	Check_Type(input, T_STRING);
	Check_Type(comments, T_ARRAY);
	Check_Type(indent_size, T_FIXNUM);
	Check_Type(max_line_length, T_FIXNUM);

	VALUE output;
	/* GC-owned buffers, so a raise during conversion doesn't leak */
	VALUE comment_structs_buf, comment_ptrs_buf;

	PgQueryProtobuf pbuf = {0};
	PgQueryDeparseResult result = {0};
	PostgresDeparseOpts deparse_opts = {0};
	deparse_opts.pretty_print = RTEST(pretty_print);
	deparse_opts.indent_size = NUM2INT(indent_size);
	deparse_opts.max_line_length = NUM2INT(max_line_length);
	deparse_opts.trailing_newline = RTEST(trailing_newline);
	deparse_opts.commas_start_of_line = RTEST(commas_start_of_line);
	deparse_opts.comment_count = RARRAY_LEN(comments);
	deparse_opts.comments = ALLOCV_N(PostgresDeparseComment *, comment_ptrs_buf, deparse_opts.comment_count);

	PostgresDeparseComment *comment_structs = ALLOCV_N(PostgresDeparseComment, comment_structs_buf, deparse_opts.comment_count);
	VALUE comment_strs = rb_ary_new_capa(deparse_opts.comment_count);

	/*
	 * Convert the comment fields. This can call back into Ruby (to_int, to_str),
	 * which may modify the comments array or the comment strings, or raise.
	 */
	for (size_t i = 0; i < deparse_opts.comment_count; i++)
	{
		PostgresDeparseComment *comment = &comment_structs[i];

		/* rb_ary_entry returns nil if the array shrank, which raises a TypeError below */
		VALUE comment_ref               = rb_ary_entry(comments, i);
		VALUE str_ref                   = rb_ivar_get(comment_ref, rb_intern("@str"));

		comment->match_location          = NUM2INT(rb_ivar_get(comment_ref, rb_intern("@match_location")));
		comment->newlines_before_comment = NUM2INT(rb_ivar_get(comment_ref, rb_intern("@newlines_before_comment")));
		comment->newlines_after_comment  = NUM2INT(rb_ivar_get(comment_ref, rb_intern("@newlines_after_comment")));

		(void) StringValueCStr(str_ref); /* to_str conversion, raises on embedded NUL */
		rb_ary_push(comment_strs, rb_str_new_frozen(str_ref));

		deparse_opts.comments[i] = comment;
	}

	/*
	 * Take the string pointers only now that no more Ruby code or allocation
	 * can run before the deparse call, so the strings can't be changed or moved.
	 */
	for (size_t i = 0; i < deparse_opts.comment_count; i++)
		deparse_opts.comments[i]->str = RSTRING_PTR(RARRAY_AREF(comment_strs, i));

	pbuf.data = StringValuePtr(input);
	pbuf.len = RSTRING_LEN(input);
	result = pg_query_deparse_protobuf_opts(pbuf, deparse_opts);

	RB_GC_GUARD(comment_strs);
	ALLOCV_END(comment_structs_buf);
	ALLOCV_END(comment_ptrs_buf);

	if (result.error) raise_ruby_deparse_error(result);

	output = rb_utf8_str_new_cstr(result.query);

	pg_query_free_deparse_result(result);

	return output;
}

/* Runs under rb_protect, so the result can be freed if building the Ruby objects raises */
static VALUE build_deparse_comments(VALUE arg)
{
	PgQueryDeparseCommentsResult *result = (PgQueryDeparseCommentsResult *) arg;
	VALUE cPgQuery, cDeparseComment;
	VALUE output = rb_ary_new();

	cPgQuery        = rb_const_get(rb_cObject, rb_intern("PgQuery"));
	cDeparseComment = rb_const_get_at(cPgQuery, rb_intern("DeparseComment"));

	for (size_t i = 0; i < result->comment_count; i++)
	{
		PostgresDeparseComment* comment = result->comments[i];
		VALUE c = rb_class_new_instance(0, NULL, cDeparseComment);
		rb_ivar_set(c, rb_intern("@str"), rb_utf8_str_new_cstr(comment->str));
		rb_ivar_set(c, rb_intern("@match_location"), INT2NUM(comment->match_location));
		rb_ivar_set(c, rb_intern("@newlines_before_comment"), INT2NUM(comment->newlines_before_comment));
		rb_ivar_set(c, rb_intern("@newlines_after_comment"), INT2NUM(comment->newlines_after_comment));
		rb_ary_push(output, c);
	}

	return output;
}

VALUE pg_query_ruby_deparse_comments_for_query(VALUE self, VALUE input)
{
	Check_Type(input, T_STRING);

	VALUE output;
	int state;
	PgQueryDeparseCommentsResult result = pg_query_deparse_comments_for_query(StringValueCStr(input));

	if (result.error) raise_ruby_deparse_comments_error(result);

	output = rb_protect(build_deparse_comments, (VALUE) &result, &state);

	pg_query_free_deparse_comments_result(result);

	if (state) rb_jump_tag(state);

	return output;
}

VALUE pg_query_ruby_normalize(VALUE self, VALUE input)
{
	Check_Type(input, T_STRING);

	VALUE output;
	PgQueryNormalizeResult result = pg_query_normalize(StringValueCStr(input));

	if (result.error) raise_ruby_normalize_error(result);

	output = rb_utf8_str_new_cstr(result.normalized_query);

	pg_query_free_normalize_result(result);

	return output;
}

/*
 * PgQuery.fingerprint(query, parser_options: PgQuery::PARSE_DEFAULT, opts: PgQuery::FINGERPRINT_DEFAULT)
 */
VALUE pg_query_ruby_fingerprint(int argc, VALUE *argv, VALUE self)
{
	VALUE input, kwargs;
	const char *kwarg_names[] = {"parser_options", "opts"};
	int kwarg_values[2];

	rb_scan_args(argc, argv, "1:", &input, &kwargs);
	Check_Type(input, T_STRING);
	get_int_kwargs(kwargs, 2, kwarg_names, kwarg_values);

	VALUE output;
	PgQueryFingerprintResult result = pg_query_fingerprint_opts(StringValueCStr(input), kwarg_values[0], kwarg_values[1]);

	if (result.error) raise_ruby_fingerprint_error(result);

	if (result.fingerprint_str) {
		output = rb_str_new2(result.fingerprint_str);
	} else {
		output = Qnil;
	}

	pg_query_free_fingerprint_result(result);

	return output;
}

VALUE pg_query_ruby_scan(VALUE self, VALUE input)
{
	Check_Type(input, T_STRING);

	VALUE output;
	PgQueryScanResult result = pg_query_scan(StringValueCStr(input));

	if (result.error) raise_ruby_scan_error(result);

	output = rb_ary_new();

	rb_ary_push(output, rb_str_new(result.pbuf.data, result.pbuf.len));
	rb_ary_push(output, rb_utf8_str_new_cstr(result.stderr_buffer));

	pg_query_free_scan_result(result);

	return output;
}

VALUE pg_query_ruby_split_with_parser(VALUE self, VALUE input)
{
	Check_Type(input, T_STRING);

	VALUE output;
	VALUE stmts;
	PgQuerySplitResult result = pg_query_split_with_parser(StringValueCStr(input));

	if (result.error) raise_ruby_split_error(result);

	output = rb_ary_new();
	stmts = rb_ary_new();

	for (int i = 0; i < result.n_stmts; i++)
	{
		VALUE stmt = rb_ary_new();
		rb_ary_push(stmt, INT2NUM(result.stmts[i]->stmt_location));
		rb_ary_push(stmt, INT2NUM(result.stmts[i]->stmt_len));
		rb_ary_push(stmts, stmt);
	}

	rb_ary_push(output, stmts);
	rb_ary_push(output, rb_utf8_str_new_cstr(result.stderr_buffer));

	pg_query_free_split_result(result);

	return output;
}

VALUE pg_query_ruby_summary(VALUE self, VALUE input, VALUE parser_options, VALUE truncate_limit)
{
	Check_Type(input, T_STRING);
	Check_Type(parser_options, T_FIXNUM);
	Check_Type(truncate_limit, T_FIXNUM);

	VALUE output;
	PgQuerySummaryParseResult result = pg_query_summary(StringValueCStr(input), NUM2INT(parser_options), NUM2INT(truncate_limit));

	if (result.error) raise_ruby_summary_error(result);

	output = rb_ary_new();

	rb_ary_push(output, rb_str_new(result.summary.data, result.summary.len));
	rb_ary_push(output, rb_utf8_str_new_cstr(result.stderr_buffer));

	pg_query_free_summary_parse_result(result);

	return output;
}

VALUE pg_query_ruby_hash_xxh3_64(VALUE self, VALUE input, VALUE seed)
{
	Check_Type(input, T_STRING);
	Check_Type(seed, T_FIXNUM);

#ifdef HAVE_LONG_LONG
	return ULL2NUM(XXH3_64bits_withSeed(StringValuePtr(input), RSTRING_LEN(input), NUM2ULONG(seed)));
#else
	return ULONG2NUM(XXH3_64bits_withSeed(StringValuePtr(input), RSTRING_LEN(input), NUM2ULONG(seed)));
#endif
	
}
