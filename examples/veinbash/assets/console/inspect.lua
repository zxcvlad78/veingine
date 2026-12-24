-- Local-only diagnostic: exact canonical typed values, no world mutation.
return function(args)
    return true, args.identity .. " | " .. args.label
end
