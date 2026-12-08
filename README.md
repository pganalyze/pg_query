# pg_query [ ![](https://img.shields.io/gem/v/pg_query.svg)](https://rubygems.org/gems/pg_query) [ ![](https://img.shields.io/gem/dt/pg_query.svg)](https://rubygems.org/gems/pg_query)

This Ruby extension uses the actual PostgreSQL server source to parse SQL queries and return the internal PostgreSQL parsetree.

In addition the extension allows you to normalize queries (replacing constant values with $n) and parse these normalized queries into a parsetree again.

When you build this extension, it builds parts of the PostgreSQL server source (see [libpg_query](https://github.com/pganalyze/libpg_query)), and then statically links it into this extension.

This may seem like a lot of complexity, but is the only reliable way of parsing all valid PostgreSQL queries.

You can find further examples and a longer rationale here: https://pganalyze.com/blog/parse-postgresql-queries-in-ruby.html

## Installation

```
gem install pg_query
```

Due to compiling parts of PostgreSQL, installation might take a while on slower systems. Expect up to 5 minutes.

## Usage

### Parsing a query

```ruby
PgQuery.parse("SELECT 1")

=> #<PgQuery::ParserResult:0x000000012ec4e9e0
  @query="SELECT 1",
  @tree=<PgQuery::ParseResult:
    version: 180006,
    stmts: [
      <PgQuery::RawStmt:
        stmt: <PgQuery::Node:
          select_stmt: <PgQuery::SelectStmt:
            distinct_clause: [],
            target_list: [
              <PgQuery::Node:
                res_target: <PgQuery::ResTarget:
                  name: "",
                  indirection: [],
                  val: <PgQuery::Node:
                    a_const: <PgQuery::A_Const:
                      ival: <PgQuery::Integer: ival: 1>,
                      isnull: false,
                      location: 7
                    >
                  >,
                  location: 7
                >
              >
            ],
            from_clause: [],
            group_clause: [],
            group_distinct: false,
            window_clause: [],
            values_lists: [],
            sort_clause: [],
            limit_option: :LIMIT_OPTION_DEFAULT,
            locking_clause: [],
            op: :SETOP_NONE,
            all: false
          >
        >,
        stmt_location: 0,
        stmt_len: 0
      >
    ]
  >,
  @warnings=[],
  @tables=nil,
  @aliases=nil,
  @cte_names=nil,
  @functions=nil
>
```

#### Parser options

By default, the input is parsed as one or more top-level SQL statements. Pass `parser_options:` with
a different parse mode to parse something else, for example a PL/pgSQL expression or assignment
(as found in the body of a PL/pgSQL function), or a type name:

* `PgQuery::PARSE_DEFAULT`: Top-level SQL statements (the default)
* `PgQuery::PARSE_TYPE_NAME`: A type name, e.g. `character varying(32)`
* `PgQuery::PARSE_PLPGSQL_EXPR`: A PL/pgSQL expression, e.g. `price * quantity FROM order_items`
* `PgQuery::PARSE_PLPGSQL_ASSIGN1` / `ASSIGN2` / `ASSIGN3`: A PL/pgSQL assignment, with a target
  name of one, two or three parts (e.g. `x := 1`, `rec.x := 1`, `ns.rec.x := 1`)

The parse mode can be combined (with `|`) with flags that change parser settings:
`PgQuery::DISABLE_BACKSLASH_QUOTE`, `PgQuery::DISABLE_STANDARD_CONFORMING_STRINGS` and
`PgQuery::DISABLE_ESCAPE_STRING_WARNING`.

`parser_options:` is accepted by `PgQuery.parse`, `PgQuery.parse_protobuf`, `PgQuery.fingerprint` and `PgQuery.summary`.

```ruby
PgQuery.parse("price * quantity FROM order_items WHERE id = order_id", parser_options: PgQuery::PARSE_PLPGSQL_EXPR).tables

=> ["order_items"]
```

### Modifying a parsed query and turning it into SQL again

This is a simple example for `deparse`, for more complex modification, use `walk!`.

```ruby
parsed_query = PgQuery.parse("SELECT * FROM users")

# Modify the parse tree in some way
parsed_query.tree.stmts[0].stmt.select_stmt.from_clause[0].range_var.relname = 'other_users'

# Turn it into SQL again
parsed_query.deparse
=> "SELECT * FROM other_users"
```

### Parsing a normalized query

```ruby
# Normalizing a query (like pg_stat_statements in Postgres 10+)
PgQuery.normalize("SELECT 1 FROM x WHERE y = 'foo'")

=> "SELECT $1 FROM x WHERE y = $2"
```

### Extracting tables from a query

```ruby
PgQuery.parse("SELECT $1 FROM x JOIN y USING (id) WHERE z = $2").tables

=> ["x", "y"]
```

### Extracting columns from a query

```ruby
PgQuery.parse("SELECT $1 FROM x WHERE x.y = $2 AND z = $3").filter_columns

=> [["x", "y"], [nil, "z"]]
```

### Summarizing a query

`PgQuery.summary` returns the same kind of information as `PgQuery.parse` (tables, functions,
CTE names, aliases, filter columns and statement types), but gathers it inside the native C
library instead of sending the full parse tree over protobuf, which is significantly faster
for large queries.

```ruby
summary = PgQuery.summary("SELECT $1 FROM x JOIN y USING (id) WHERE z = $2")

summary.tables
=> ["x", "y"]

summary.statement_types
=> ["SelectStmt"]

# Like PgQuery.parse(query).truncate(40), except the limit has to be passed in up front
PgQuery.summary("SELECT a, b, c, d, e, f FROM xyz WHERE a = b", truncate_limit: 40).truncated_query

=> "SELECT ... FROM xyz WHERE a = b"
```

See the comments on `PgQuery::SummaryParserResult` for how it differs from `PgQuery::ParserResult`.

### Fingerprinting a query

```ruby
PgQuery.parse("SELECT 1").fingerprint

=> "50fde20626009aba"

PgQuery.parse("SELECT 2; --- comment").fingerprint

=> "50fde20626009aba"

# Faster fingerprint method that is implemented inside the native C library
PgQuery.fingerprint("SELECT $1")

=> "50fde20626009aba"
```

By default, relation references are fingerprinted following the Postgres 18+ query ID behavior:
In SELECT/DML statements the alias name replaces the relation name when present, and schema names
are ignored. Sequences of two or more digits in relation names are also ignored, so that queries on
date/number-suffixed tables (e.g. partitions like `orders_2024_01`) get the same fingerprint.

You can change this by passing a combination of fingerprint options, to both `PgQuery.fingerprint` and
`PgQuery::ParserResult#fingerprint`:

* `PgQuery::FINGERPRINT_RANGEVAR_IGNORE_ALIASES`: Always fingerprint relation names, and ignore aliases
* `PgQuery::FINGERPRINT_RANGEVAR_INCLUDE_SCHEMA`: Also fingerprint schema names in SELECT/DML statements
* `PgQuery::FINGERPRINT_RANGEVAR_PG17_COMPAT`: Both of the above, matching how Postgres 17 and earlier
  calculate query IDs, and how pg_query 6.x and earlier fingerprinted relation references
* `PgQuery::FINGERPRINT_FULL_RELNAME`: Fingerprint the full relation name, including digit sequences

```ruby
PgQuery.fingerprint("SELECT * FROM public.sales s")

=> "93a3bbe18171c380"

PgQuery.fingerprint("SELECT * FROM public.sales s", opts: PgQuery::FINGERPRINT_RANGEVAR_PG17_COMPAT)

=> "78d676e53f612747"

PgQuery.parse("SELECT * FROM orders_2024_01").fingerprint(opts: PgQuery::FINGERPRINT_FULL_RELNAME)

=> "3cc2d1ca3f22c9bf"
```

`PgQuery.fingerprint` also accepts `parser_options:` (see [Parser options](#parser-options)), e.g.
`PgQuery.fingerprint("a + 1", parser_options: PgQuery::PARSE_PLPGSQL_EXPR)`.

### Scanning a query into tokens

```ruby
PgQuery.scan('SELECT 1 --comment')

=> [<PgQuery::ScanResult: version: 160001, tokens: [
<PgQuery::ScanToken: start: 0, end: 6, token: :SELECT, keyword_kind: :RESERVED_KEYWORD>,
<PgQuery::ScanToken: start: 7, end: 8, token: :ICONST, keyword_kind: :NO_KEYWORD>,
<PgQuery::ScanToken: start: 9, end: 18, token: :SQL_COMMENT, keyword_kind: :NO_KEYWORD>]>,
 []]
```

### Walking the parse tree

For generalized use, PgQuery provides `walk!` as a means to recursively work with the parsed query.

This can be used to create a bespoke pretty printer:

```ruby
parsed_query = PgQuery.parse "SELECT * FROM tbl"
parsed_query.walk! { |node, k, v, location| puts k }
```

More usefully, this can be used to rewrite a query. For example:

```ruby
parsed_query.walk! do |node, k, v, location|
  next unless k.eql?(:range_var) || k.eql?(:relation)
  next if v.relname.nil?
  v.relname = "X_" + v.relname
end

parsed_query.deparse
```

There are some caveats, and limitations, in this example.

First, some of the tree nodes are frozen. You can replace them, but you cannot modify in place.

Second, table rewriting is a bit more nuanced than this example. While this will rewrite the table names, it will
not correctly handle all CTEs, or rewrite columns with explicit table names.

## Supported Ruby Versions

Currently tested and officially supported Ruby versions:

* CRuby 3.2
* CRuby 3.3
* CRuby 3.4
* CRuby 4.0

Not supported:

* JRuby: `pg_query` relies on a C extension, which is discouraged / not properly supported for JRuby
* TruffleRuby: GraalVM [does not support sigjmp](https://www.graalvm.org/reference-manual/llvm/NativeExecution/), which is used by the Postgres error handling code (`pg_query` uses a copy of the Postgres parser & error handling code)

## Developer tasks

### Update libpg_query source

In order to update to a newer Postgres parser, first update [libpg_query](https://github.com/pganalyze/libpg_query) to the new Postgres version and tag a release.

Once that is done, follow the following steps:

1. Update `LIB_PG_QUERY_TAG` and `LIB_PG_QUERY_SHA256SUM` in `Rakefile`

2. Run `rake update_source` to update the source code

3. Commit the `Rakefile` and the modified files in `ext/pg_query` to this source tree and make a PR


## Resources

See [libpg_query](https://github.com/pganalyze/libpg_query/blob/15-latest/README.md#resources) for pg_query in other languages, as well as products/tools built on pg_query.

## Original Author

- [Lukas Fittl](mailto:lukas@fittl.com)


## Special Thanks to

- [Jack Danger Canty](https://github.com/JackDanger), for significantly improving deparsing


## License

PostgreSQL server source code, used under the [PostgreSQL license](https://www.postgresql.org/about/licence/).<br>
Portions Copyright (c) 1996-2026, The PostgreSQL Global Development Group<br>
Portions Copyright (c) 1994, The Regents of the University of California

All other parts are licensed under the 3-clause BSD license, see LICENSE file for details.<br>
Copyright (c) 2015, Lukas Fittl <lukas@fittl.com><br>
Copyright (c) 2016-2026, Duboce Labs, Inc. (pganalyze) <team@pganalyze.com>
