#!/usr/bin/perl -w

#############################################################################
# Writen against Strawberry Perl
#############################################################################
use strict;
use Getopt::Long;

# PDF tool kit binary location - change for your installation 
my($pdftk) = "c:\\Program Files (x86)\\richsoftware\\pdftk.exe";

# General variables
my($i, $cmd, $rc, @data);
my($pw) = "";


#############################################################################
# Flags to control output
#############################################################################
my($help)     = 0;
my($debug)    = 0;
my($burst)    = 0;
my($ccw)      = 0;
my($cw)       = 0;
my($oneEighty)= 0;
my($rot)      = "";
my($inFile)   = "";
my($append)   = "";
my($outFile)  = "";
my($ipw)      = "";
my($apw)      = "";
my($opw)      = "";
my($delete)   = "";
my(@pages);  
my($totalPages) = 0;

# Process all the parameters
GetOptions("h|help"         => \$help,
           "i|in=s"         => \$inFile,
           "a|append=s"     => \$append,
           "dbg|debug"      => \$debug,
           "b|burst"        => \$burst,
           "r|rotate=s"     => \$rot,
           "o|out=s"        => \$outFile,
           "d|delete=s"     => \$delete,
           "t|total=i"      => \$totalPages,
           "ipw=s"          => \$ipw,
           "apw=s"          => \$apw,
           "opw=s"          => \$opw,
           "ccw"            => \$ccw,
           "cw"             => \$cw,
           "one|oneeighty"  => \$oneEighty,
           "<>",         \&optErrorHandler);
           
           
# Make sure the binary exists
if (! -e $pdftk) {
   printf "Error: PDFtk utility '$pdftk' not found\n";
   exit 30;
}

#############################################################################
# Do help
#############################################################################
if (($help) || ($Getopt::Long::error) || ($inFile eq ""))
  {
    print "This program process PDF files\n";
    print "pdfUtil.pl -i|n file -d[elete] list | -a[ppend] file [-ipw pw] [-apw pw] [-opw pw] [-r[otate] list]\n";
    print "      [-ccw|-cw|-one[eighty] [-o[ut] file] [-b[urst]] [-h|elp] [-deb|debug] \n\n";
    print "-in   file   - required input file name\n";
    print "-out  file   - optional output file name, defaults to in file-out\n";
    print "-append      - optional 2nd file to append\n";
    print "-delete list - one or more pages to delete, command seperated list or range, no spaces.\n";
    print "-total i     - total number of pages in the pdf, optional\n";
    print "-ipw wp      - input file pw\n";
    print "-apw wp      - append file pw\n";
    print "-opw wp      - output file pw, defaults to input password, if any\n";
    print "-burst       - extract all pages to individual files\n";
    print "-rotate list - one or more pages to rotate, command seperated list or range, no spaces.\n";
    print "               or rotate * for all pages\n";
    print "-cw | -ccw | oneeighty - direction to rotate pages\n";
    print "-help        - This help file\n"; 
    print "-debug       - enable debug mode\n";
    print "e.g pdfUtil.pl -i in.pdf -d 2,3,6-9   - Deletes pages 2,3,6,7,8,9 and writes in-out.pdf\n";
    print "    pdfUtil.pl -i in1.pdf -a in2.pdf  - Appends in2.pdf to in1.pdf and writes in1-out.pdf\n";
    print "    pdfUtil.pl -i in1.pdf -r 2,3 -ccw - Rotate pages 2 & 3 CCW and writes in1-out.pdf\n";
    print "    pdfUtil.pl -i in1.pdf -ipw passwd - Remove the PDF password and writes in1-out.pdf\n";
    print "Note: supports RC4 40/128 bit and AES 128/256 bit encryption; output uses AES 256 bit\n";
    exit 30;
  }

# Build the output file name if not provided
if ($outFile eq "") {
   $outFile = $inFile;

   # Rename the input file
   do {
   @data = parseFileName($inFile);
   $inFile = $data [0] . $data [1] . $data [2] . "-old" . $data [3];
   $cmd =  "rename \"" . $outFile . "\" \"$inFile\"";
   } while (-e $inFile );
   $rc = system($cmd);
   if ($rc != 0) {
      print "Error '$cmd' failed\b";
   }
} # End if outFile


# Set default rotation if necessary
$cw = 1 if (($cw == 0) & ($ccw == 0) && ($oneEighty == 0));

# Don't allow both delete and rotate
if (($delete ne "") && ($rot ne "")) {
   print("Error: only one delete or rotate command is allowed\n");
   exit(99);
}

# Correct for the special case of rotate *
if ($rot eq "*") {
   #Get the total pages
   $cmd = "\"" . $pdftk . "\"" . " A=" . $inFile . " dump_data_annots 2>nul";
   open(IN, "$cmd |")   || die "Error: Could not open $cmd\n";
   @data = <IN>;
   close(IN);
   foreach $i (@data) {
      if (word($i, 1) eq "NumberOfPages:") {
         $rot = "1-" . word($i, 2);
      }
   }
} # End if rotation


# Put the delete/rotate pages in order
@pages = parseCommaString($delete) if ($delete ne "");
@pages = parseCommaString($rot) if ($rot ne "");

print("Infile '$inFile', outfile '$outFile', append '$append', total pages $totalPages, pages '@pages'\n") if ($debug); 

############################################################################# 
# Verify the input
#############################################################################
if (! -f $inFile) {
   print("Error: file '$inFile' not found\n");
   exit(99);
}

# Verify the append file (if any)
if (($append ne "") && (! -f $append)) {
   print("Error: file '$append' not found\n");
   exit(99);
}

# Verify the output
if (-f $outFile) {
   print("Error: file '$outFile' already exists\n");
   exit(99);
}

#############################################################################
# Set password modes if necessary
#############################################################################
if ($ipw ne "") {
   # Set a default output password
   if ($opw eq "") {
      $opw = $ipw;
   }
   
   $ipw = " A=$ipw";
}

if ($apw ne "") {
   $apw = " B=$apw";
}

if ($opw ne "") {
   # Allow everything: printing, changes, assembly, copying, commenting, forms...
   $opw = " user_pw $opw allow AllFeatures";
}

#############################################################################
# Check the rotation flags
#############################################################################
if (($rot ne "") && (!$ccw) && (!$cw) && (!$oneEighty)) {
   print("Error: Rotation must be: cw, ccw or oneeighty\n");
   exit(99);
}

#############################################################################
# What action to perform
#############################################################################
if ($delete ne "") {
   # Are we in page delete mode
   #Get the total pages
   if ($totalPages == 0) {
      $cmd = "\"" . $pdftk . "\"" . " A=\"" . $inFile . "\"";
      $cmd = $cmd . " input_pw" . $ipw if ($ipw ne "");
      $cmd = $cmd . " dump_data_annots 2>nul";                                                       

      print("cmd '$cmd'\n") if ($debug);
      open(IN, "$cmd |")   || die "Error: Could not open $cmd\n";
      @data = <IN>;
      close(IN);
      foreach $i (@data) {
         if (word($i, 1) eq "NumberOfPages:") {
            $totalPages = word($i, 2);
         }
      }
   } # end if total pages
      
   print("Total pages $totalPages\n") if ($debug);
      
   # Without the page count the pages after the last deleted one would be lost
   if ($totalPages == 0) {
      print("Error: could not read the page count of '$inFile' (wrong password?)\n");
      exit(99);
   }
                                                                             
   # Build the delete command
   $cmd = " cat ";
   for ($i = 1; $i <= $pages[$#pages]; $i++) {
      if (isMember($i, @pages) == 0) {
         $cmd = $cmd . " A$i"
      };
   }
   $cmd = $cmd . " A$i-end" if ($i <= $totalPages);
   
   # Sample output 
   #pdftk A=testPW.pdf input_pw PROMPT cat A1-2 A5-end output removed.pdf  owner_pw test verbose 
   #pdftk A=test.pdf cat A1-2 A5-end output removed.pdf   
   $pw = "";
   $pw = " input_pw" . $ipw if ($ipw ne "");
   $cmd = "\"" . $pdftk . "\"" . " A=\"" . $inFile ."\"" . $pw . $cmd . " output \"" . $outFile . "\"" . $opw;

   print("cmd '$cmd'\n") if ($debug);
   $rc = system($cmd);
   print("Return code $rc\n") if ($debug);
} # End if delete

#############################################################################
# Append mode
#############################################################################
elsif ($append ne "") {
   if (($ipw ne "") && ($apw ne "")) {
       $pw = " input_pw $ipw $apw";
   }
   elsif ($ipw ne "") {
       $pw = " input_pw $ipw";
   }
   elsif ($apw ne "") {
       $pw = " input_pw $apw";
   }
   
   # We are in append mode
   #pdftk.exe" A=testPW.pdf B=testPW2.pdf input_pw A=PROMPT B=PROMPT cat output testPW-out.pdf
   $cmd = "\"" . $pdftk . "\"" . " A=\"" . $inFile . "\" B=\"" . $append . "\"" . $pw . " cat  output \"" . $outFile . "\"" . $opw;
   print("cmd '$cmd'\n") if ($debug);
   $rc = system($cmd);
   print("Return code $rc\n") if ($debug);
}

#############################################################################
# Extract all pages - burst
#############################################################################
elsif ($burst) {
   if ($ipw ne "") {
       $pw = " input_pw $ipw";
   }
   
   #pdftk.exe" testPW.pdf input_pw test burst"
   $cmd = "\"" . $pdftk . "\" A=\"" . $inFile . "\"" . $pw . " burst ";
   print("cmd '$cmd'\n") if ($debug);
   $rc = system($cmd);
   print("Return code $rc\n") if ($debug);
}

#############################################################################
# Rotate pages 
#############################################################################
elsif ($rot ne "") {
   if ($ipw ne "") {
       $pw = " input_pw $ipw";
   }
   
   # fix the rotation
   if    ($cw)        {$rot = "right";}
   elsif ($ccw)       {$rot = "left";}
   elsif ($oneEighty) {$rot = "down";}
   else               {$rot = "north";}
        
   #pdftk.exe" testPW.pdf input_pw test burst"
   $cmd = "\"" . $pdftk . "\" A=\"" . $inFile . "\"" . $pw . " rotate ";
       
   for ($i = 1; $i <= $pages[$#pages]; $i++) {
      if (isMember($i, @pages) == 1) {
         $cmd = $cmd . " $i" . $rot;
      };
   }
   $cmd = $cmd . " $i-end" . $rot if ($i <= $totalPages);

   $cmd = $cmd . " output \"" . $outFile . "\"" . $opw;
   print("cmd '$cmd'\n") if ($debug);
   $rc = system($cmd);
   print("Return code $rc\n") if ($debug);
}   
#############################################################################
# The remove password only case
#############################################################################
elsif ($ipw ne "") {
   $pw = " input_pw $ipw $apw";
      
   # We are in PW remove mode
   $cmd = "\"" . $pdftk . "\"" . " A=\"" . $inFile . "\"" . $pw . " cat  output \"" . $outFile . "\"";
   print("cmd '$cmd'\n") if ($debug);
   $rc = system($cmd);
   print("Return code $rc\n") if ($debug);
}
#############################################################################
# Error case
#############################################################################
else {
   # Error case
   print("Error: only delete, append, burst or rotate command allowed\n");
   exit(99);
}

exit(0);

#############################################################################
# Function: @array = parseCommaString($string)
# 
# Description: This parses a comma separated numeric range string of the form:
#                                   1,3,4,4-6,5-7  (no spaces allowed)
#
# Returns: a sorted, non-duplicated array of numbers:  1 3 4 5 6 7
#############################################################################
sub parseCommaString {
   my($string) = @_;
   my($i, $j, @array, $start, $end);
   
   # Parse the commas
   @array = split(/,/, $string);
   
   # Process all the entries to build a list
   for ($i = 0; $i <= $#array; $i++) {    
      # See if any array item is a list e.g.  2-10
      if (index($array[$i], "-") > 0) {
         # yes this is a range
         ($start, $end) = split(/-/, $array[$i]);
         $array[$i] = $start;
         for ($j = $start+1; $j <= $end; $j++) {
            $array[$#array+1] = $j;
         }
      } # end if index
   } # End for i

   # Put the array in order
   @array = sort { $a <=> $b } @array;
   
   # remove duplicates 
   for ($i = 0; $i < $#array; $i++) {
      if ($array[$i] eq $array[$i+1]) {
         while ($array[$i] eq $array[$i+1]) { 
            splice(@array, $i+1, 1);
         } # end while
      } # end if
   } # end for
   return(@array);
} # End sub parseCommaString

################################################################################
#
# Function: word(string, n)
# 
# Purpose: This returns the n th word.  "n" is origin 1
#
# Returns: the word or a null string if there is none.
################################################################################
sub word
   {
   my($string, $num) = @_;
   my($wordVal) = "";
   my(@array);
   $num = 0 if ($#_ == 0);

   @array = split(/\s+/, strip($string));

   $num--;
   $wordVal = $array [$num] if (($num <= $#array) && ($num >= 0));
   return($wordVal);
   } # End word
   
#################################################################################
#
# Function: strip(string, [opts], [char])
# 
# Purpose: To remove leading and trailing white space characters, including
#          spaces, tabs and carriage controls.  
#
# opts  -  'l', 't' or 'b', for leading, trailing or both.  default is both.
# char  -  character to remove, default is whitespace
#
# Returns: striped string
#################################################################################
sub strip
   {
   my($strip, $opts, $char) = @_;
   my($cr, $lf, $ctrlz, $tab, $space);

   # Was there an option
   $opts = "b" if ($#_ == 0);
   $opts = "b" if (($opts ne "l") && ($opts ne "t"));

 
   # Use  whitespace unless the user passed a character
   if ($#_ < 2)
      {
      $cr    = sprintf("\r");
      $lf    = sprintf("\n");
      $ctrlz = sprintf("%d", 0x1a);
      $tab   = sprintf("\t");
      $space = " ";
      }
   else
      {   
      $cr = $lf = $ctrlz = $tab = $space = $char;  
      }

   #Strip the trailing white spaces
   while ((length($strip) > 0) && (($opts eq "b") || ($opts eq "t")) &&
          ((substr($strip, length($strip)-1, 1) eq $space)||
           (substr($strip, length($strip)-1, 1) eq $cr)   || 
           (substr($strip, length($strip)-1, 1) eq $lf)   ||
           (substr($strip, length($strip)-1, 1) eq $tab)  ||
           (substr($strip, length($strip)-1, 1) eq $ctrlz)  ) )
      {
      chop($strip); 
      } 

   #Strip the leading spaces
   while ((($opts eq "b") || ($opts eq "l")) && 
          ((substr($strip, 0, 1) eq $space) || (substr($strip, 0, 1) eq $tab)))
         {
         $strip = substr($strip, 1);
         }

   return($strip);
} # End strip   

#############################################################################
# Function: bool isMember(question, @given)
# 
# Description: This function verifies that "question" if found in the array
# "given".  This is case insensitive!
# Returns: 1 for is a member
#          0 otherwise
#############################################################################
sub isMember
{
    my($question, @given) = @_;
    my($i, $temp);

    # Change the question to upper case
    $question =~ tr/a-z/A-Z/;

    for ($i = 0; $i <= $#given; $i++)
    {
   $temp = $given [$i];
   $temp =~ tr/a-z/A-Z/;
   return(1) if ($temp eq $question);
    }
    return(0);
} # End isMember