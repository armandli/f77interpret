C     Units: OPEN and CLOSE with their specifiers, REWIND, BACKSPACE,
C     ENDFILE, and the units that need no OPEN
      PROGRAM UNITS
      CHARACTER*8 NAME, C
      LOGICAL THERE
      NAME = 'one'
      OPEN (UNIT=10, FILE=NAME, STATUS='new', FORM='FORMATTED',
     &      ACCESS='SEQUENTIAL')
      DO 10 I = 1, 5
   10 WRITE (10, '(A, I2)') 'line', I
      WRITE (10, *) 'list', 1.5, 7
      CLOSE (10)
      CALL SHOW('one')
C     a WRITE ends the file there
      OPEN (10, FILE='one', STATUS='OLD')
      READ (10, '(A)') C
      READ (10, '(A)') C
      BACKSPACE 10
      WRITE (10, '(A)') 'new 2'
      CLOSE (10)
      CALL SHOW('one')
      OPEN (10, FILE='one', ACCESS='APPEND')
      WRITE (10, '(A)') 'appended'
      BACKSPACE 10
      READ (10, '(A)') C
      PRINT *, C
      CLOSE (10)
      OPEN (10, FILE='one', POSITION='APPEND', ACTION='WRITE')
      WRITE (10, '(A)') 'again'
      READ (10, '(A)', IOSTAT=I) C
      CLOSE (10)
      PRINT *, I
      CALL SHOW('one')
C     ENDFILE
      OPEN (10, FILE='one', ACTION='READWRITE')
      WRITE (10, '(A)') 'x'
      ENDFILE 10
      READ (10, '(A)', IOSTAT=I) C
      BACKSPACE 10
      WRITE (10, '(A)') 'y'
      PRINT *, I
      CLOSE (10)
      CALL SHOW('one')
C     units without OPEN
      N = 41
      WRITE (N + 1, '(A)') 'unit 42'
      REWIND N + 1
      READ (42, '(A)') C
      PRINT *, C
      CLOSE (42)
      CALL SHOW('fort.42')
      OPEN (42, FILE='fort.42', STATUS='REPLACE')
      CLOSE (42, STATUS='DELETE')
C     two units, one after the other
      OPEN (11, FILE='a')
      OPEN (12, FILE='b')
      DO 20 I = 1, 3
      WRITE (11, '(I3)') I
   20 WRITE (12, '(I3)') 10 * I
      REWIND 11
      REWIND 12
      DO 30 I = 1, 3
      READ (11, '(I3)') J
      READ (12, '(I3)') K
   30 PRINT *, J, K
C     the same unit with another file
      OPEN (11, FILE='one')
      READ (11, '(A)') C
      PRINT *, C
C     BLANK
      OPEN (12, BLANK='ZERO')
      REWIND 12
      WRITE (12, '(A)') '1 2 ', '1 2 '
      REWIND 12
      READ (12, '(I4)') I
      READ (12, '(BN, I4)') J
      PRINT *, I, J
C     errors
      OPEN (13, FILE='none', STATUS='OLD', IOSTAT=I)
      OPEN (13, FILE='one', STATUS='NEW', IOSTAT=J)
      NAME = 'bad'
      OPEN (13, FILE='one', STATUS=NAME, IOSTAT=K)
      PRINT *, I, J, K
      OPEN (13, FILE='no/such', ERR=40)
      PRINT *, 'not here'
   40 OPEN (13, FILE='one', ACTION='READ')
      WRITE (13, '(A)', IOSTAT=I) 'x'
      CLOSE (13)
      NAME = 'scratch'
      OPEN (13, FILE='x', STATUS=NAME, IOSTAT=J)
      OPEN (13, STATUS='SCRATCH')
      CLOSE (13, STATUS='KEEP', IOSTAT=K)
      PRINT *, I, J, K
      CLOSE (77)
      REWIND 77
      BACKSPACE (77, IOSTAT=I)
      PRINT *, I
      END
      SUBROUTINE SHOW(NAME)
      CHARACTER*(*) NAME
      CHARACTER*40 LINE
      OPEN (20, FILE=NAME, STATUS='OLD')
      PRINT *, NAME
   10 READ (20, '(A)', END=20) LINE
      PRINT '('' |'', A)', LINE
      GO TO 10
   20 CLOSE (20)
      END
