module PgQuery
  # Parses the given query, and returns a ParserResult
  #
  # Pass parser_options to change how the query is parsed, e.g. PgQuery::PARSE_TYPE_NAME to
  # parse a type name, or PgQuery::PARSE_PLPGSQL_EXPR to parse a PL/pgSQL expression. These
  # can be combined (with |) with the PgQuery::DISABLE_* flags to change parser settings.
  def self.parse(query, parser_options: PARSE_DEFAULT)
    result, stderr = parse_protobuf(query, parser_options: parser_options)

    begin
      result = if PgQuery::ParseResult.method(:decode).arity == 1
                 PgQuery::ParseResult.decode(result)
               elsif PgQuery::ParseResult.method(:decode).arity == -1
                 PgQuery::ParseResult.decode(result, recursion_limit: 1_000)
               else
                 raise ArgumentError, 'Unsupported protobuf Ruby API'
               end
    rescue Google::Protobuf::ParseError => e
      raise PgQuery::ParseError.new(format('Failed to parse tree: %s', e.message), __FILE__, __LINE__, -1)
    end

    warnings = []
    stderr.each_line do |line|
      next unless line[/^WARNING/]
      warnings << line.strip
    end

    PgQuery::ParserResult.new(query, result, warnings)
  end

  class ParserResult
    attr_reader :query, :tree, :warnings

    def initialize(query, tree, warnings = [])
      @query = query
      @tree = tree
      @warnings = warnings
      @tables = nil
      @aliases = nil
      @cte_names = nil
      @functions = nil
    end

    # Protobuf's default recursion limit is below the nesting depth the parser
    # accepts, so raise it the way PgQuery.parse and PgQuery.deparse do - otherwise
    # copying the tree of a deeply nested query fails.
    def dup_tree
      if ParseResult.method(:encode).arity == 1
        ParseResult.decode(ParseResult.encode(@tree))
      elsif ParseResult.method(:encode).arity == -1
        ParseResult.decode(ParseResult.encode(@tree, recursion_limit: 1_000), recursion_limit: 1_000)
      else
        raise ArgumentError, 'Unsupported protobuf Ruby API'
      end
    end

    def tables
      tables_with_details.map { |t| t[:name] }.uniq
    end

    def select_tables
      tables_with_details.select { |t| t[:type] == :select }.map { |t| t[:name] }.uniq
    end

    def dml_tables
      tables_with_details.select { |t| t[:type] == :dml }.map { |t| t[:name] }.uniq
    end

    def ddl_tables
      tables_with_details.select { |t| t[:type] == :ddl }.map { |t| t[:name] }.uniq
    end

    # Returns function names, ignoring their argument types. This may be insufficient
    # if you need to disambiguate two functions with the same name but different argument
    # types.
    def functions
      functions_with_details.map { |f| f[:function] }.uniq
    end

    def ddl_functions
      functions_with_details.select { |f| f[:type] == :ddl }.map { |f| f[:function] }.uniq
    end

    def call_functions
      functions_with_details.select { |f| f[:type] == :call }.map { |f| f[:function] }.uniq
    end

    def cte_names
      load_objects! if @cte_names.nil?
      @cte_names
    end

    def aliases
      load_objects! if @aliases.nil?
      @aliases
    end

    def tables_with_details
      load_objects! if @tables.nil?
      @tables
    end

    def functions_with_details
      load_objects! if @functions.nil?
      @functions
    end

    protected

    # Parses the query and finds table and function references
    #
    # Note we use ".to_ary" on arrays from the Protobuf library before
    # passing them to concat, because of https://bugs.ruby-lang.org/issues/18140
    def load_objects!
      @tables = [] # types: select, dml, ddl
      @cte_names = []
      @aliases = {}
      @functions = [] # types: call, ddl

      # A CTE name is only in scope for the statement that defines it, so each
      # top-level statement is walked with its own CTE scope. Otherwise a CTE in
      # one statement masks a real relation of the same name referenced in a
      # later statement, and that relation goes unreported.
      @tree.stmts.each { |raw_stmt| load_objects_in_statement!(raw_stmt.stmt) }

      @tables.uniq!
      @cte_names.uniq!
    end

    def load_objects_in_statement!(toplevel_statement) # rubocop:disable Metrics/CyclomaticComplexity
      @statement_cte_names = []
      @cte_self_reference_locations = []

      statements = [toplevel_statement]
      from_clause_items = [] # types: select, dml, ddl
      subselect_items = []
      call_items = [] # CALL fn()

      loop do
        statement = statements.shift
        if statement
          case statement.node
          when :list
            statements += statement.list.items
          # The following statement types do not modify tables and are added to from_clause_items
          # (and subsequently @tables)
          when :select_stmt
            subselect_items.concat(statement.select_stmt.target_list.to_ary)
            subselect_items << statement.select_stmt.where_clause if statement.select_stmt.where_clause
            subselect_items.concat(statement.select_stmt.sort_clause.collect { |h| h.sort_by.node })
            subselect_items.concat(statement.select_stmt.group_clause.to_ary)
            subselect_items << statement.select_stmt.having_clause if statement.select_stmt.having_clause
            subselect_items.concat(statement.select_stmt.values_lists.to_ary)

            case statement.select_stmt.op
            when :SETOP_NONE
              (statement.select_stmt.from_clause || []).each do |item|
                from_clause_items << { item: item, type: :select }
              end
            when :SETOP_UNION, :SETOP_EXCEPT, :SETOP_INTERSECT
              statements << PgQuery::Node.new(select_stmt: statement.select_stmt.larg) if statement.select_stmt.larg
              statements << PgQuery::Node.new(select_stmt: statement.select_stmt.rarg) if statement.select_stmt.rarg
            end

            if statement.select_stmt.with_clause
              record_cte_self_references!(statement.select_stmt.with_clause)
              cte_statements, cte_names = statements_and_cte_names_for_with_clause(statement.select_stmt.with_clause)
              @cte_names.concat(cte_names)
              @statement_cte_names.concat(cte_names)
              statements.concat(cte_statements)
            end

            if statement.select_stmt.into_clause
              from_clause_items << { item: PgQuery::Node.new(range_var: statement.select_stmt.into_clause.rel), type: :ddl }
            end
          # The following statements modify the contents of a table
          when :insert_stmt, :update_stmt, :delete_stmt
            value = statement.inner
            from_clause_items << { item: PgQuery::Node.new(range_var: value.relation), type: :dml }
            statements << value.select_stmt if statement.node == :insert_stmt && value.select_stmt

            if statement.node == :update_stmt
              value.from_clause.each do |item|
                from_clause_items << { item: item, type: :select }
              end
              subselect_items.concat(statement.update_stmt.target_list.to_ary)
            end

            subselect_items << statement.update_stmt.where_clause if statement.node == :update_stmt && statement.update_stmt.where_clause
            subselect_items << statement.delete_stmt.where_clause if statement.node == :delete_stmt && statement.delete_stmt.where_clause

            if statement.node == :delete_stmt
              statement.delete_stmt.using_clause.each do |using_clause|
                from_clause_items << { item: using_clause, type: :select }
              end
            end

            subselect_items.concat(value.returning_clause.exprs.to_ary) if value.returning_clause

            if statement.node == :insert_stmt && value.on_conflict_clause
              subselect_items.concat(value.on_conflict_clause.target_list.to_ary)
              subselect_items << value.on_conflict_clause.where_clause if value.on_conflict_clause.where_clause
            end

            if value.with_clause
              record_cte_self_references!(value.with_clause)
              cte_statements, cte_names = statements_and_cte_names_for_with_clause(value.with_clause)
              @cte_names.concat(cte_names)
              @statement_cte_names.concat(cte_names)
              statements.concat(cte_statements)
            end
          # MERGE writes to its target relation and reads from the source
          when :merge_stmt
            from_clause_items << { item: PgQuery::Node.new(range_var: statement.merge_stmt.relation), type: :dml }
            from_clause_items << { item: statement.merge_stmt.source_relation, type: :select } if statement.merge_stmt.source_relation
            subselect_items << statement.merge_stmt.join_condition if statement.merge_stmt.join_condition
            statement.merge_stmt.merge_when_clauses.each do |item|
              next unless item.node == :merge_when_clause
              subselect_items << item.merge_when_clause.condition if item.merge_when_clause.condition
              subselect_items.concat(item.merge_when_clause.target_list.to_ary)
              subselect_items.concat(item.merge_when_clause.values.to_ary)
            end
            subselect_items.concat(statement.merge_stmt.returning_clause.exprs.to_ary) if statement.merge_stmt.returning_clause

            if statement.merge_stmt.with_clause
              record_cte_self_references!(statement.merge_stmt.with_clause)
              cte_statements, cte_names = statements_and_cte_names_for_with_clause(statement.merge_stmt.with_clause)
              @cte_names.concat(cte_names)
              @statement_cte_names.concat(cte_names)
              statements.concat(cte_statements)
            end
          when :copy_stmt
            from_clause_items << { item: PgQuery::Node.new(range_var: statement.copy_stmt.relation), type: :dml } if statement.copy_stmt.relation
            statements << statement.copy_stmt.query
          when :call_stmt
            call_items << statement.call_stmt
          # The following statement types are DDL (changing table structure)
          when :alter_table_stmt
            case statement.alter_table_stmt.objtype
            when :OBJECT_INDEX # Index
              # ignore `ALTER INDEX index_name`
            else
              from_clause_items << { item: PgQuery::Node.new(range_var: statement.alter_table_stmt.relation), type: :ddl }
            end
          when :create_stmt
            from_clause_items << { item: PgQuery::Node.new(range_var: statement.create_stmt.relation), type: :ddl }
          when :create_table_as_stmt
            if statement.create_table_as_stmt.into && statement.create_table_as_stmt.into.rel
              from_clause_items << { item: PgQuery::Node.new(range_var: statement.create_table_as_stmt.into.rel), type: :ddl }
            end
            statements << statement.create_table_as_stmt.query if statement.create_table_as_stmt.query
          when :truncate_stmt
            from_clause_items += statement.truncate_stmt.relations.map { |r| { item: r, type: :ddl } }
          when :view_stmt
            from_clause_items << { item: PgQuery::Node.new(range_var: statement.view_stmt.view), type: :ddl }
            statements << statement.view_stmt.query
          when :index_stmt
            from_clause_items << { item: PgQuery::Node.new(range_var: statement.index_stmt.relation), type: :ddl }
            statement.index_stmt.index_params.each do |p|
              next if p.index_elem.expr.nil?
              subselect_items << p.index_elem.expr
            end
            subselect_items << statement.index_stmt.where_clause if statement.index_stmt.where_clause
          when :create_trig_stmt
            from_clause_items << { item: PgQuery::Node.new(range_var: statement.create_trig_stmt.relation), type: :ddl }
          when :rule_stmt
            from_clause_items << { item: PgQuery::Node.new(range_var: statement.rule_stmt.relation), type: :ddl }
          when :vacuum_stmt
            from_clause_items += statement.vacuum_stmt.rels.map { |r| { item: PgQuery::Node.new(range_var: r.vacuum_relation.relation), type: :ddl } if r.node == :vacuum_relation }
          when :refresh_mat_view_stmt
            from_clause_items << { item: PgQuery::Node.new(range_var: statement.refresh_mat_view_stmt.relation), type: :ddl }
          when :drop_stmt
            objects = statement.drop_stmt.objects.map do |obj|
              case obj.node
              when :list
                obj.list.items.map { |obj2| obj2.string.sval if obj2.node == :string }
              when :string
                obj.string.sval
              end
            end
            case statement.drop_stmt.remove_type
            when :OBJECT_TABLE
              @tables += objects.map { |r| { name: r.join('.'), type: :ddl } }
            when :OBJECT_RULE, :OBJECT_TRIGGER
              @tables += objects.map { |r| { name: r[0..-2].join('.'), type: :ddl } }
            when :OBJECT_FUNCTION
              # Only one function can be dropped in a statement
              obj = statement.drop_stmt.objects[0].object_with_args
              @functions << { function: obj.objname.map { |f| f.string.sval }.join('.'), type: :ddl }
            end
          when :grant_stmt
            objects = statement.grant_stmt.objects
            case statement.grant_stmt.objtype
            when :OBJECT_COLUMN # Column
              # FIXME
            when :OBJECT_TABLE # Table
              from_clause_items += objects.map { |o| { item: o, type: :ddl } }
            when :OBJECT_SEQUENCE # Sequence
              # FIXME
            end
          when :lock_stmt
            from_clause_items += statement.lock_stmt.relations.map { |r| { item: r, type: :ddl } }
          # The following are other statements that don't fit into query/DML/DDL
          when :explain_stmt
            statements << statement.explain_stmt.query
          when :create_function_stmt
            @functions << {
              function: statement.create_function_stmt.funcname.map { |f| f.string.sval }.join('.'),
              type: :ddl
            }
          when :rename_stmt
            if statement.rename_stmt.rename_type == :OBJECT_FUNCTION
              original_name = statement.rename_stmt.object.object_with_args.objname.map { |f| f.string.sval }.join('.')
              new_name = statement.rename_stmt.newname
              @functions += [
                { function: original_name, type: :ddl },
                { function: new_name, type: :ddl }
              ]
            end
          when :prepare_stmt
            statements << statement.prepare_stmt.query
          end
        end

        next_item = subselect_items.shift
        if next_item
          case next_item.node
          when :list
            subselect_items += next_item.list.items.to_ary
          when :a_expr
            %w[lexpr rexpr].each do |side|
              elem = next_item.a_expr.public_send(side)
              next unless elem
              if elem.is_a?(Array) # FIXME: this needs to traverse a list
                subselect_items += elem
              else
                subselect_items << elem
              end
            end
          when :bool_expr
            subselect_items.concat(next_item.bool_expr.args.to_ary)
          when :boolean_test
            subselect_items << next_item.boolean_test.arg
          when :coalesce_expr
            subselect_items.concat(next_item.coalesce_expr.args.to_ary)
          when :min_max_expr
            subselect_items.concat(next_item.min_max_expr.args.to_ary)
          when :null_test
            subselect_items << next_item.null_test.arg
          when :res_target
            subselect_items << next_item.res_target.val
          when :sub_link
            statements << next_item.sub_link.subselect
          when :func_call
            # See also CALL below
            subselect_items.concat(next_item.func_call.args.to_ary)
            subselect_items.concat(next_item.func_call.agg_order.to_ary)
            subselect_items << next_item.func_call.agg_filter if next_item.func_call.agg_filter
            subselect_items << PgQuery::Node.new(window_def: next_item.func_call.over) if next_item.func_call.over
            @functions << {
              function: next_item.func_call.funcname.map { |f| f.string.sval }.join('.'),
              type: :call
            }
          when :sort_by
            subselect_items << next_item.sort_by.node
          when :window_def
            subselect_items.concat(next_item.window_def.partition_clause.to_ary)
            subselect_items.concat(next_item.window_def.order_clause.to_ary)
            subselect_items << next_item.window_def.start_offset if next_item.window_def.start_offset
            subselect_items << next_item.window_def.end_offset if next_item.window_def.end_offset
          when :case_expr
            subselect_items.concat(next_item.case_expr.args.map { |arg| arg.case_when.expr })
            subselect_items.concat(next_item.case_expr.args.map { |arg| arg.case_when.result })
            subselect_items << next_item.case_expr.defresult
          when :type_cast
            subselect_items << next_item.type_cast.arg
          end
        end

        # CALL fn()
        next_item = call_items.shift
        if next_item
          # Treat as a sub-select. Note the difference in underscore in func_call versus the above.
          subselect_items.concat(next_item.funccall.args.to_ary)
          @functions << {
            function: next_item.funccall.funcname.map { |f| f.string.sval }.join('.'),
            type: :call
          }
        end

        next_item = from_clause_items.shift
        if next_item && next_item[:item]
          case next_item[:item].node
          when :join_expr
            from_clause_items << { item: next_item[:item].join_expr.larg, type: next_item[:type] }
            from_clause_items << { item: next_item[:item].join_expr.rarg, type: next_item[:type] }
            subselect_items << next_item[:item].join_expr.quals
          when :row_expr
            from_clause_items += next_item[:item].row_expr.args.map { |a| { item: a, type: next_item[:type] } }
          when :range_var
            rangevar = next_item[:item].range_var
            next if cte_reference?(rangevar, next_item[:type])

            table = [rangevar.schemaname, rangevar.relname].reject { |s| s.nil? || s.empty? }.join('.')
            @tables << {
              name: table,
              type: next_item[:type],
              location: rangevar.location,
              schemaname: (rangevar.schemaname unless rangevar.schemaname.empty?),
              relname: rangevar.relname,
              inh: rangevar.inh,
              relpersistence: rangevar.relpersistence
            }
            @aliases[rangevar.alias.aliasname] = table if rangevar.alias
          when :range_subselect
            statements << next_item[:item].range_subselect.subquery
          when :range_function
            subselect_items += next_item[:item].range_function.functions
          end
        end

        break if subselect_items.empty? && statements.empty? && from_clause_items.empty?
      end
    end

    def statements_and_cte_names_for_with_clause(with_clause)
      statements = []
      cte_names = []

      with_clause.ctes.each do |item|
        next unless item.node == :common_table_expr
        cte_names << item.common_table_expr.ctename
        statements << item.common_table_expr.ctequery
      end

      [statements, cte_names]
    end

    # Determines whether a RangeVar refers to a CTE rather than to a relation.
    #
    # Only plain (SELECT-style) references can resolve to a CTE: a CTE is not a
    # valid target for DML (INSERT/UPDATE/DELETE/COPY) or DDL, so those always
    # name a real relation even when a CTE in the same statement shares the name.
    def cte_reference?(rangevar, type)
      return false unless type == :select
      return false unless rangevar.schemaname.empty?
      return false unless @statement_cte_names.include?(rangevar.relname)

      !@cte_self_reference_locations.include?(rangevar.location)
    end

    # A non-recursive CTE is not visible inside its own definition, so a
    # reference to its own name there resolves to a real relation:
    #
    #   WITH users AS (SELECT * FROM users) SELECT * FROM users
    #                              ^^^^^ the table          ^^^^^ the CTE
    #
    # Records the locations of those self-references so they are not mistaken
    # for CTE references. Locations uniquely identify a RangeVar occurrence,
    # which keeps the outer (genuine) CTE reference above excluded.
    def record_cte_self_references!(with_clause)
      return if with_clause.recursive

      with_clause.ctes.each do |item|
        next unless item.node == :common_table_expr

        record_self_references_for_cte!(item.common_table_expr)
      end
    end

    def record_self_references_for_cte!(cte)
      return if cte.ctequery.nil?
      return if @statement_cte_names.include?(cte.ctename)

      record_self_references_in(cte.ctequery, cte.ctename)
    end

    # Depth-first scan of a CTE definition for unqualified RangeVars matching
    # the CTE's own name.
    #
    # This deliberately avoids #walk!, which yields every node and iterates all
    # of PgQuery::Node's oneof fields. Following the oneof directly via #inner
    # keeps this proportional to the nodes actually present.
    def record_self_references_in(node, cte_name)
      case node
      when PgQuery::Node
        record_self_references_in(node.inner, cte_name)
      when PgQuery::RangeVar
        @cte_self_reference_locations << node.location if cte_self_reference?(node, cte_name)
      when Google::Protobuf::RepeatedField
        node.each { |child| record_self_references_in(child, cte_name) }
      when Google::Protobuf::MessageExts
        record_self_references_in_message(node, cte_name)
      end
    end

    def record_self_references_in_message(message, cte_name)
      with_clause = message.class.descriptor.lookup('with_clause')&.get(message)
      return record_self_references_in_shadowing_with(with_clause, cte_name) if shadows_cte?(with_clause, cte_name)

      message.class.descriptor.each do |field_descriptor|
        child = field_descriptor.get(message)
        next unless child.is_a?(Google::Protobuf::MessageExts) || child.is_a?(Google::Protobuf::RepeatedField)

        record_self_references_in(child, cte_name)
      end
    end

    def shadows_cte?(with_clause, cte_name)
      return false unless with_clause.is_a?(PgQuery::WithClause)

      with_clause.ctes.any? { |item| item.node == :common_table_expr && item.common_table_expr.ctename == cte_name }
    end

    # A nested WITH that redefines the CTE's name shadows it: the statement body,
    # later siblings and (if RECURSIVE) every definition in that WITH see the
    # inner CTE, so only the definitions up to and including the redefinition
    # can still reference the real relation.
    def record_self_references_in_shadowing_with(with_clause, cte_name)
      return if with_clause.recursive

      with_clause.ctes.each do |item|
        record_self_references_in(item.common_table_expr.ctequery, cte_name) if item.node == :common_table_expr
        break if item.node == :common_table_expr && item.common_table_expr.ctename == cte_name
      end
    end

    def cte_self_reference?(node, cte_name)
      node.schemaname.empty? &&
        node.relname == cte_name &&
        !node.location.negative?
    end
  end
end
