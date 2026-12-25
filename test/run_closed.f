C     Files opened while a standard stream is closed: none takes its place
      CHARACTER*8 C, D
      OPEN (10, FILE='named')
      OPEN (11, STATUS='SCRATCH')
      WRITE (10, '(A)') 'record 1'
      WRITE (11, '(A)') 'record 1'
      PRINT *, 'output'
      CALL FLUSH(6)
      WRITE (0, '(A)', IOSTAT=J) 'error'
      WRITE (10, '(A)') 'record 2'
      WRITE (11, '(A)') 'record 2'
      REWIND 11
      READ (5, '(A)', IOSTAT=I) C
      READ (11, '(A, /, A)') C, D
      WRITE (12, '(A, 1X, A, I3)') C, D, I
      END
